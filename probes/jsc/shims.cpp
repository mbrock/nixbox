// What Bun's prebuilt JavaScriptCore expects its embedder to define.
//
// Bun links JSC against its own allocator (the mi_* C interface), and the
// engine calls a few Bun__ hooks. This probe is not Bun, so it supplies the
// smallest correct versions: CRT-heap allocations with a header, the
// "nothing is trimmed" feature state, and SHA-1 for Wasm streaming.
#include <cstdint>
#include <cstdlib>
#include <cstring>

// ---- mi_* allocator over the CRT heap ---------------------------------------
// Every block remembers its base and requested size just below it, so free,
// realloc and usable_size work for aligned and unaligned blocks alike.
namespace {
struct Header {
    void *base;
    size_t size;
};

void *allocate(size_t size, size_t alignment, bool zero)
{
    if (alignment < 16) alignment = 16;
    if (alignment & (alignment - 1)) return nullptr;
    const size_t total = size + alignment + sizeof(Header);
    if (total < size) return nullptr;
    void *base = zero ? std::calloc(1, total) : std::malloc(total);
    if (!base) return nullptr;
    const uintptr_t start = reinterpret_cast<uintptr_t>(base) + sizeof(Header);
    auto *block = reinterpret_cast<Header *>((start + alignment - 1) & ~(uintptr_t)(alignment - 1));
    block[-1] = {base, size};
    return block;
}

void *reallocate(void *block, size_t size)
{
    if (!block) return allocate(size, 16, false);
    void *grown = allocate(size, 16, false);
    if (!grown) return nullptr;
    const size_t old = static_cast<Header *>(block)[-1].size;
    std::memcpy(grown, block, old < size ? old : size);
    std::free(static_cast<Header *>(block)[-1].base);
    return grown;
}

void *orAbort(void *block)
{
    if (!block) std::abort();
    return block;
}

// JSC only passes these handles back to us; a single static stands in.
char dummyHeap;
} // namespace

struct mi_heap_s;
struct mi_theap_s;

extern "C" {
void *mi_malloc(size_t size) noexcept { return allocate(size, 16, false); }
void *mi_zalloc(size_t size) noexcept { return allocate(size, 16, true); }
void *mi_malloc_aligned(size_t size, size_t alignment) noexcept { return allocate(size, alignment, false); }
void *mi_zalloc_aligned(size_t size, size_t alignment) noexcept { return allocate(size, alignment, true); }
void *mi_realloc(void *block, size_t size) noexcept { return reallocate(block, size); }
void *mi_new(size_t size) { return orAbort(allocate(size, 16, false)); }
void *mi_new_aligned(size_t size, size_t alignment) { return orAbort(allocate(size, alignment, false)); }
void mi_free(void *block) noexcept
{
    if (block) std::free(static_cast<Header *>(block)[-1].base);
}
size_t mi_usable_size(const void *block) noexcept { return block ? static_cast<const Header *>(block)[-1].size : 0; }

void *mi_heap_malloc(mi_heap_s *, size_t size) noexcept { return allocate(size, 16, false); }
void *mi_heap_malloc_aligned(mi_heap_s *, size_t size, size_t alignment) noexcept { return allocate(size, alignment, false); }
void *mi_heap_realloc(mi_heap_s *, void *block, size_t size) noexcept { return reallocate(block, size); }
// Refusing to manage a reserved range makes JSC keep its own reservation logic.
bool mi_manage_os_memory_ex(void *, size_t, bool, bool, bool, int, bool, void **) noexcept { return false; }
mi_heap_s *mi_heap_new_in_arena(void *) { return reinterpret_cast<mi_heap_s *>(&dummyHeap); }
mi_theap_s *mi_theap_get_default(void) { return reinterpret_cast<mi_theap_s *>(&dummyHeap); }
void mi_collect(bool) noexcept { }
void mi_heap_collect(mi_heap_s *, bool) { }
void mi_theap_collect(mi_theap_s *, bool) noexcept { }
void mi_on_thread_idle(void) { }

// ---- Bun__ hooks --------------------------------------------------------------
// RemovableFeatureState (AOTRemovableFeature.h): 536 bytes, all zero means a
// complete engine with no feature trimmed, so the removal paths never run.
alignas(8) extern const unsigned char Bun__removableFeatureState[536] = {};
[[noreturn]] void Bun__abortForRemovedFeature(uint16_t) { std::abort(); }
[[noreturn]] void Bun__throwForRemovedFeature() { std::abort(); }
[[noreturn]] void Bun__throwForRemovedFunction() { std::abort(); }
[[noreturn]] void Bun__removableFeatureName() { std::abort(); }
void Bun__didFinishFirstCollectionOfCompiledProgram() { }

// WTF asks shell32 for user folders, which an app container should not
// import. Failing makes it fall back; E_FAIL is what callers check for.
static long __stdcall noFolderPath(void *, int, void *, unsigned long, wchar_t *path)
{
    if (path) path[0] = 0;
    return static_cast<long>(0x80004005L);
}
void *__imp_SHGetFolderPathW = reinterpret_cast<void *>(&noFolderPath);

// ICU and WTF read time zone and locale details from the registry when it is
// there. Registry imports have failed Xbox activation (nixbox's PE import
// audit bans them), so every key reads as absent and callers fall back.
static long __stdcall noRegistry() { return 2; } // ERROR_FILE_NOT_FOUND
void *__imp_RegOpenKeyExW = reinterpret_cast<void *>(&noRegistry);
void *__imp_RegQueryValueExW = reinterpret_cast<void *>(&noRegistry);
void *__imp_RegEnumKeyExW = reinterpret_cast<void *>(&noRegistry);
void *__imp_RegQueryInfoKeyW = reinterpret_cast<void *>(&noRegistry);
void *__imp_RegCloseKey = reinterpret_cast<void *>(&noRegistry);
}

// ---- SHA-1 for JSC::Wasm::SourceHasher (128-byte context) ----------------------
namespace {
struct Sha1 {
    uint32_t h[5];
    uint64_t length;
    uint8_t buffer[64];
};
static_assert(sizeof(Sha1) <= 128);

uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

void block(Sha1 &s, const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
        else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
        else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
        else f = b ^ c ^ d, k = 0xCA62C1D6;
        const uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d, d = c, c = rol(b, 30), b = a, a = t;
    }
    s.h[0] += a, s.h[1] += b, s.h[2] += c, s.h[3] += d, s.h[4] += e;
}

void update(Sha1 &s, const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        s.buffer[s.length++ % 64] = data[i];
        if (s.length % 64 == 0) block(s, s.buffer);
    }
}
} // namespace

// The engine passes std::span<const uint8_t> and std::array<uint8_t, 20>& by
// the Win64 ABI: a span is a 16-byte aggregate passed by reference.
struct ByteSpan {
    const uint8_t *data;
    size_t size;
};

extern "C" void Bun__initializeSHA1(void *context)
{
    auto &s = *static_cast<Sha1 *>(context);
    s = {{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, 0, {}};
}

extern "C" void Bun__updateSHA1(void *context, const ByteSpan &bytes)
{
    update(*static_cast<Sha1 *>(context), bytes.data, bytes.size);
}

extern "C" void Bun__finishSHA1(void *context, uint8_t (&digest)[20])
{
    auto &s = *static_cast<Sha1 *>(context);
    const uint64_t bits = s.length * 8;
    const uint8_t one = 0x80, zero = 0;
    update(s, &one, 1);
    while (s.length % 64 != 56) update(s, &zero, 1);
    for (int i = 7; i >= 0; --i) {
        const uint8_t byte = uint8_t(bits >> (8 * i));
        update(s, &byte, 1);
    }
    for (int i = 0; i < 20; ++i) digest[i] = uint8_t(s.h[i / 4] >> (24 - 8 * (i % 4)));
}
