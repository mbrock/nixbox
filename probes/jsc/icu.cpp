// Bun's repacked ICU data stores some items (mostly display names, including
// root's) as zstd frames over a dictionary in sicudt.lib. ICU asks the
// embedder to expand each item through this hook; without it number and date
// formatting fail. Bun implements it in Rust (src/icu_data); this is the same
// contract over libzstd. Expanded items are cached for the process lifetime.
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

extern "C" const unsigned char bun_icu_zstd_dict[];
extern "C" const unsigned int bun_icu_zstd_dict_size;

extern "C" const void *bun_icu_maybe_decompress(const void *item, int32_t *length)
{
    // Other items have 0xda 0x27 at bytes 2 and 3, so they never start like a zstd frame.
    if (!item || std::memcmp(item, "\x28\xB5\x2F\xFD", 4)) return item;

    static std::mutex lock;
    static std::map<const void *, std::pair<void *, int32_t>> cache;
    static ZSTD_DCtx *context = ZSTD_createDCtx();
    static ZSTD_DDict *dictionary = ZSTD_createDDict(bun_icu_zstd_dict, bun_icu_zstd_dict_size);
    std::lock_guard guard{lock};
    if (auto it = cache.find(item); it != cache.end()) {
        *length = it->second.second;
        return it->second.first;
    }
    // ICU's table of contents gives no length for the last item; the frame
    // then delimits itself.
    const size_t available = *length > 0 ? size_t(*length) : ZSTD_FRAMEHEADERSIZE_MAX + ZSTD_BLOCKSIZE_MAX * 64;
    const size_t frame = ZSTD_findFrameCompressedSize(item, available);
    const unsigned long long size = ZSTD_getFrameContentSize(item, available);
    if (ZSTD_isError(frame) || size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR || size > INT32_MAX)
        return item;
    void *out = std::malloc((size_t(size) + 15) & ~size_t(15));
    if (!out) return item;
    const size_t written = ZSTD_decompress_usingDDict(context, out, size_t(size), item, frame, dictionary);
    if (ZSTD_isError(written) || written != size) {
        std::free(out);
        return item;
    }
    cache.emplace(item, std::pair{out, int32_t(size)});
    *length = int32_t(size);
    return out;
}
