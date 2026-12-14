// The two calls an app embedding Bun's prebuilt JavaScriptCore (library.nix)
// must make around JSC's C API. See README.md, "Embedding the library".
#pragma once
#include <JavaScriptCore/JavaScript.h>

#ifdef __cplusplus
extern "C" {
#endif

// Call once per process, before any other JavaScriptCore call. Selects
// bmalloc's system-heap mode (Bun's allocator arena is not there) and sets
// JSC options, which JSC reads once when it creates its first VM. `options`
// is NULL or space-separated JSC options without the JSC_ prefix, such as
// "useJIT=false" or "reportDFGCompileTimes=true".
void nixbox_jsc_initialize(const char *options);

// Use instead of JSGlobalContextRelease. Bun's fork releases without taking
// the API lock, and destroying the VM without it aborts; this releases under
// a JSC::JSLockHolder, as upstream JavaScriptCore does.
void nixbox_jsc_release_context(JSGlobalContextRef context);

#ifdef __cplusplus
}
#endif
