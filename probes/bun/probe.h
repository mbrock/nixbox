#pragma once
#include <stdio.h>
#include <wchar.h>

// First 16 hex digits of SHA-256("nixbox"), computed on Linux with sha256sum.
#define BUN_PROBE_SHA "c1fe99c9e558a069"

#define BUN_IPC_W 16
#define BUN_IPC_H 9

// The IPC probe's grid: a cursor and one byte per tile.
typedef struct {
    int cx, cy;
    unsigned char tiles[BUN_IPC_W * BUN_IPC_H];
} BunIpcGrid;

#ifdef __cplusplus
extern "C" {
#endif
// Both directories end in a backslash. Each returns the number of failed checks.
int bun_probe(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir);
int bun_ipc(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir);
int bun_t3(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir);
// The grid as Bun's latest update left it, for drawing.
void bun_ipc_snapshot(BunIpcGrid *grid);
#ifdef __cplusplus
}
#endif
