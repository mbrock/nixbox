// Desktop console driver for probe.c, to check its logic under Wine before
// the console: `wine wine-driver.exe [ipc]` beside bun.exe, bun-imports.txt
// and ipc.js.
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
    return bun_probe(stdout, dir, dir);
}
