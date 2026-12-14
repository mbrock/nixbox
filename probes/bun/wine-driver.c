// Desktop console driver for probe.c, to check its logic under Wine before
// the console: `wine wine-driver.exe [ipc|t3]` beside bun.exe, bun-imports.txt,
// ipc.js, and for t3 t3-driver.js and t3-workload.js.
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

#include "probe.h"

int wmain(int argc, wchar_t **argv)
{
    wchar_t dir[MAX_PATH];
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    *(wcsrchr(dir, L'\\') + 1) = 0;
    if (argc > 1 && !wcscmp(argv[1], L"ipc")) return bun_ipc(stdout, dir, dir);
    if (argc > 1 && !wcscmp(argv[1], L"t3")) return bun_t3(stdout, dir, dir);
    return bun_probe(stdout, dir, dir);
}
