// Desktop console driver for probe.c, to check its logic under Wine before
// the console: `wine wine-driver.exe` beside bun.exe and bun-imports.txt.
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

#include "probe.h"

int wmain(void)
{
    wchar_t dir[MAX_PATH];
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    *(wcsrchr(dir, L'\\') + 1) = 0;
    return bun_probe(stdout, dir, dir);
}
