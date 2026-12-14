// Can a Linux-built Bun run inside an Xbox app container? Three checks, each
// flushed to the report before it starts so a crash still leaves a trail:
//
//   1. resolve every function bun.exe imports (eager and delay-loaded), by
//      loading each DLL and looking each name up, from bun-imports.txt;
//   2. run bun.exe -e EXPR as a child process, its stdout and stderr in a
//      LocalState file, first as built and then with JSC's JIT disabled;
//   3. map bun.exe itself as a module, so the loader resolves its eager
//      imports exactly as it would at process start.
//
// The desktop imports in probe.def are deliberate: the app partition of the
// SDK hides LoadLibraryExW and CreateProcessW, and finding out whether the
// console honours them is the point.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "probe.h"

// Hidden from the app partition; probe.def imports them from KERNELBASE.
__declspec(dllimport) HANDLE WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                                                DWORD, HANDLE);
#ifndef STARTF_USESTDHANDLES
#define STARTF_USESTDHANDLES 0x00000100
#endif

#define LOG(...) (fprintf(report, __VA_ARGS__), fputc('\n', report), fflush(report))

// One function, ending in the sum it prints, so a byte-for-byte match proves
// the interpreter, tiered JIT (fib), Bun's native crypto and the fs module.
static const wchar_t script[] =
    L"const f=n=>n<2?n:f(n-1)+f(n-2);"
    L"const h=new Bun.CryptoHasher('sha256').update('nixbox').digest('hex');"
    L"const out=['bun '+Bun.version+' '+Bun.revision.slice(0,8),"
    L"'platform '+process.platform+' '+process.arch,"
    L"'fib(27) '+f(27),'sha256(nixbox) '+h.slice(0,16),"
    L"'json '+JSON.stringify({xbox:[1,2,3].map(x=>x*x)}),"
    L"'dfg compiles of fib '+require('bun:jsc').numberOfDFGCompiles(f)].join('\\n');"
    L"require('fs').writeFileSync(process.env.BUN_PROBE_FS,out+'\\n');"
    L"console.log(out);";

static int check_imports(FILE *report, const wchar_t *list_path)
{
    FILE *list = _wfopen(list_path, L"r");
    if (!list) {
        LOG("FAIL imports: cannot open import list");
        return 1;
    }
    char line[512], current[128] = "";
    HMODULE module = NULL;
    int dlls = 0, names = 0, missing_dlls = 0, missing_names = 0, missing_eager = 0;
    while (fgets(line, sizeof line, list)) {
        char kind[16], dll[128], symbol[256];
        if (sscanf(line, "%15s %127s %255s", kind, dll, symbol) != 3) continue;
        int eager = strcmp(kind, "eager") == 0;
        if (strcmp(dll, current) != 0) {
            strcpy(current, dll);
            wchar_t wide[128];
            MultiByteToWideChar(CP_UTF8, 0, dll, -1, wide, 128);
            module = LoadLibraryExW(wide, NULL, 0);
            ++dlls;
            if (!module) {
                ++missing_dlls;
                LOG("  MISSING dll %s (%s): error %lu", dll, kind, GetLastError());
            }
        }
        ++names;
        if (!module) {
            missing_eager += eager;
            ++missing_names;
            continue;
        }
        FARPROC proc = symbol[0] == '#'
                           ? GetProcAddress(module, (LPCSTR)(ULONG_PTR)atoi(symbol + 1))
                           : GetProcAddress(module, symbol);
        if (!proc) {
            ++missing_names;
            missing_eager += eager;
            LOG("  MISSING %s!%s (%s)", dll, symbol, kind);
        }
    }
    fclose(list);
    LOG("%s imports: %d DLLs, %d names; %d DLLs and %d names missing, %d of them eager",
        missing_eager ? "FAIL" : "PASS", dlls, names, missing_dlls, missing_names, missing_eager);
    return missing_eager != 0;
}

static int run_bun(FILE *report, const wchar_t *bun, const wchar_t *dir, const wchar_t *label,
                   const wchar_t *jit)
{
    wchar_t out_path[MAX_PATH], fs_path[MAX_PATH];
    swprintf(out_path, MAX_PATH, L"%lsbun-%ls.out", dir, label);
    swprintf(fs_path, MAX_PATH, L"%lsbun-%ls.fs", dir, label);
    DeleteFileW(out_path);
    DeleteFileW(fs_path);
    SetEnvironmentVariableW(L"BUN_PROBE_FS", fs_path);
    SetEnvironmentVariableW(L"BUN_JSC_useJIT", jit);
    // Bun's install cache and transpiler cache otherwise look in the profile.
    SetEnvironmentVariableW(L"BUN_RUNTIME_TRANSPILER_CACHE_PATH", L"0");

    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    HANDLE out = CreateFileW(out_path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, NULL);
    if (out == INVALID_HANDLE_VALUE) {
        LOG("FAIL run %ls: cannot create output file: error %lu", label, GetLastError());
        return 1;
    }
    size_t length = wcslen(bun) + wcslen(script) + 16;
    wchar_t *command = malloc(length * sizeof *command);
    swprintf(command, length, L"\"%ls\" -e \"%ls\"", bun, script);
    STARTUPINFOW startup = {sizeof startup};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = NULL;
    startup.hStdOutput = out;
    startup.hStdError = out;
    PROCESS_INFORMATION process;
    LOG("run %ls (BUN_JSC_useJIT=%ls): starting", label, jit);
    BOOL started = CreateProcessW(bun, command, NULL, NULL, TRUE,
                                  CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, NULL, dir,
                                  &startup, &process);
    DWORD error = GetLastError();
    free(command);
    CloseHandle(out);
    if (!started) {
        LOG("FAIL run %ls: CreateProcessW error %lu", label, error);
        return 1;
    }
    DWORD waited = WaitForSingleObject(process.hProcess, 60000);
    if (waited != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 99);
        LOG("FAIL run %ls: no exit within 60 s", label);
    }
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    LOG("run %ls: exit code 0x%lx", label, code);

    int ok = waited == WAIT_OBJECT_0 && code == 0;
    const wchar_t *paths[] = {out_path, fs_path};
    const char *names[] = {"stdout+stderr", "fs file"};
    char text[2048];
    for (int i = 0; i < 2; ++i) {
        FILE *f = _wfopen(paths[i], L"r");
        size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
        if (f) fclose(f);
        text[n] = 0;
        ok = ok && strstr(text, "fib(27) 196418") && strstr(text, "sha256(nixbox) " BUN_PROBE_SHA);
        LOG("  %s (%zu bytes):", names[i], n);
        for (char *row = strtok(text, "\r\n"); row; row = strtok(NULL, "\r\n")) LOG("    %s", row);
    }
    LOG("%s run %ls", ok ? "PASS" : "FAIL", label);
    return !ok;
}

static int map_bun(FILE *report, const wchar_t *bun)
{
    LOG("map bun.exe: starting");
    HMODULE module = LoadLibraryExW(bun, NULL, 0);
    if (!module) {
        LOG("FAIL map bun.exe: LoadLibraryExW error %lu", GetLastError());
        return 1;
    }
    LOG("PASS map bun.exe: eager imports resolved at %p", (void *)module);
    return 0;
}

int bun_probe(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir)
{
    wchar_t bun[MAX_PATH], list[MAX_PATH];
    swprintf(bun, MAX_PATH, L"%lsbun.exe", package_dir);
    swprintf(list, MAX_PATH, L"%lsbun-imports.txt", package_dir);
    LOG("bun probe: package %ls", package_dir);
    int failures = check_imports(report, list);
    failures += run_bun(report, bun, output_dir, L"jit", L"1");
    failures += run_bun(report, bun, output_dir, L"nojit", L"0");
    failures += map_bun(report, bun);
    LOG("COMPLETE: %d failed checks", failures);
    return failures;
}
