#pragma once
#include <stdio.h>
#include <wchar.h>

// First 16 hex digits of SHA-256("nixbox"), computed on Linux with sha256sum.
#define BUN_PROBE_SHA "c1fe99c9e558a069"

#ifdef __cplusplus
extern "C"
#endif
    // Both directories end in a backslash. Returns the number of failed checks.
    int bun_probe(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir);
