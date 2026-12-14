// Can a persistent bun.exe child drive an interactive UI? The host sends
// simulated controller frames down a pipe to ipc.js and applies the batched
// tile updates it returns to the grid the SDL view draws. An independent C
// model of the same rules checks every frame. Each phase is flushed to the
// report before it starts so a hang or crash still leaves a trail.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "probe.h"

// Hidden from the app partition; probe.def imports them from KERNELBASE.
__declspec(dllimport) BOOL WINAPI CreatePipe(PHANDLE, PHANDLE, LPSECURITY_ATTRIBUTES, DWORD);
__declspec(dllimport) HANDLE WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                                                DWORD, HANDLE);
__declspec(dllimport) BOOL WINAPI SetHandleInformation(HANDLE, DWORD, DWORD);
#ifndef HANDLE_FLAG_INHERIT
#define HANDLE_FLAG_INHERIT 0x00000001
#endif
#ifndef STARTF_USESTDHANDLES
#define STARTF_USESTDHANDLES 0x00000100
#endif

#define LOG(...) (fprintf(report, __VA_ARGS__), fputc('\n', report), fflush(report))
#define W BUN_IPC_W
#define H BUN_IPC_H

typedef struct {
    HANDLE process, in, out; // child, our write end of its stdin, our read end of its stdout
    char buffer[65536];
    size_t start, end;
    double spawned_at;
} Child;

static SRWLOCK ui_lock = SRWLOCK_INIT;
static BunIpcGrid ui; // what the view draws, built only from Bun's updates

void bun_ipc_snapshot(BunIpcGrid *out)
{
    AcquireSRWLockShared(&ui_lock);
    *out = ui;
    ReleaseSRWLockShared(&ui_lock);
}

static double now_us(void)
{
    static LARGE_INTEGER frequency;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e6 / (double)frequency.QuadPart;
}

static uint32_t model_hash(const BunIpcGrid *g)
{
    uint32_t h = 0x811c9dc5u;
    for (int i = 0; i < W * H; ++i) h = (h ^ g->tiles[i]) * 0x01000193u;
    h = (h ^ (uint32_t)g->cx) * 0x01000193u;
    return (h ^ (uint32_t)g->cy) * 0x01000193u;
}

static void model_apply(BunIpcGrid *g, char e)
{
    if (e == 'U' && g->cy > 0) --g->cy;
    if (e == 'D' && g->cy < H - 1) ++g->cy;
    if (e == 'L' && g->cx > 0) --g->cx;
    if (e == 'R' && g->cx < W - 1) ++g->cx;
    if (e == 'A') g->tiles[g->cy * W + g->cx] ^= 1;
    if (e == 'B') memset(g->tiles + g->cy * W, 0, W);
}

// Deterministic controller input: 0-3 events a frame.
static uint32_t seed = 12345;
static void frame_events(char *events)
{
    int n = 0;
    seed = seed * 1664525u + 1013904223u;
    for (int count = (seed >> 24) % 4; n < count; ++n) {
        seed = seed * 1664525u + 1013904223u;
        events[n] = "UDLRAB"[(seed >> 16) % 6];
    }
    if (!n) events[n++] = '-';
    events[n] = 0;
}

static int write_line(Child *c, const char *line)
{
    DWORD written;
    return WriteFile(c->in, line, (DWORD)strlen(line), &written, NULL) && written == strlen(line);
}

// One line without its newline, or NULL at end of stream.
static char *read_line(Child *c)
{
    for (;;) {
        char *newline = memchr(c->buffer + c->start, '\n', c->end - c->start);
        if (newline) {
            *newline = 0;
            char *line = c->buffer + c->start;
            c->start = newline + 1 - c->buffer;
            return line;
        }
        if (c->start) {
            memmove(c->buffer, c->buffer + c->start, c->end - c->start);
            c->end -= c->start;
            c->start = 0;
        }
        DWORD got;
        if (c->end == sizeof c->buffer ||
            !ReadFile(c->out, c->buffer + c->end, (DWORD)(sizeof c->buffer - c->end), &got, NULL) || !got)
            return NULL;
        c->end += got;
    }
}

static int start_child(FILE *report, Child *c, const wchar_t *package_dir, const wchar_t *output_dir,
                       const wchar_t *label)
{
    memset(c, 0, sizeof *c);
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    HANDLE child_in, child_out;
    if (!CreatePipe(&child_in, &c->in, &inherit, 0) || !CreatePipe(&c->out, &child_out, &inherit, 0)) {
        LOG("FAIL %ls: CreatePipe error %lu", label, GetLastError());
        return 0;
    }
    // Only the child's ends may be inherited, or it never sees end of input.
    SetHandleInformation(c->in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(c->out, HANDLE_FLAG_INHERIT, 0);
    wchar_t err_path[MAX_PATH], command[2 * MAX_PATH];
    swprintf(err_path, MAX_PATH, L"%lsbun-ipc-%ls.err", output_dir, label);
    HANDLE child_err = CreateFileW(err_path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
    swprintf(command, 2 * MAX_PATH, L"\"%lsbun.exe\" \"%lsipc.js\"", package_dir, package_dir);
    STARTUPINFOW startup = {sizeof startup};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_in;
    startup.hStdOutput = child_out;
    startup.hStdError = child_err;
    wchar_t bun[MAX_PATH];
    swprintf(bun, MAX_PATH, L"%lsbun.exe", package_dir);
    PROCESS_INFORMATION process;
    c->spawned_at = now_us();
    BOOL started = CreateProcessW(bun, command, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL,
                                  output_dir, &startup, &process);
    DWORD error = GetLastError();
    CloseHandle(child_in);
    CloseHandle(child_out);
    if (child_err != INVALID_HANDLE_VALUE) CloseHandle(child_err);
    if (!started) {
        LOG("FAIL %ls: CreateProcessW error %lu", label, error);
        return 0;
    }
    CloseHandle(process.hThread);
    c->process = process.hProcess;
    return 1;
}

static int wait_ready(FILE *report, Child *c, const char *label)
{
    char *line = read_line(c);
    if (!line || strncmp(line, "ready ", 6)) {
        LOG("FAIL %s: no ready line (%s)", label, line ? line : "end of stream");
        return 0;
    }
    LOG("%s: '%s' %.1f ms after CreateProcessW", label, line, (now_us() - c->spawned_at) / 1000);
    return 1;
}

static int compare_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void log_latency(FILE *report, const char *phase, double *us, int n)
{
    qsort(us, n, sizeof *us, compare_double);
    LOG("  %s round trip ms: p50 %.3f  p95 %.3f  p99 %.3f  max %.3f", phase, us[n / 2] / 1000,
        us[n * 95 / 100] / 1000, us[n * 99 / 100] / 1000, us[n - 1] / 1000);
}

static BunIpcGrid model;
static int frame_number, mismatches;
static char sent_events[2048][8];
static double sent_at[2048];

static void send_frame(Child *c, int slot)
{
    char line[32];
    frame_events(sent_events[slot]);
    sprintf(line, "f %d %s\n", frame_number + slot, sent_events[slot]);
    sent_at[slot] = now_us();
    write_line(c, line);
}

// Apply Bun's update for the frame in `slot` to the view, advance the model,
// and compare them: cursor, every tile and Bun's hash must all agree.
static int receive_frame(FILE *report, Child *c, int slot, double *latency)
{
    char *line = read_line(c);
    double t = now_us();
    int n, cx, cy, consumed;
    unsigned long hash;
    if (!line || sscanf(line, "u %d %d %d %lu %n", &n, &cx, &cy, &hash, &consumed) != 4 ||
        n != frame_number + slot) {
        LOG("FAIL frame %d: bad update '%s'", frame_number + slot, line ? line : "end of stream");
        return 0;
    }
    *latency = t - sent_at[slot];
    AcquireSRWLockExclusive(&ui_lock);
    ui.cx = cx;
    ui.cy = cy;
    for (char *op = line + consumed; *op && *op != '-';) {
        int x, y, v, used;
        if (sscanf(op, "%d,%d,%d%n", &x, &y, &v, &used) != 3) break;
        ui.tiles[y * W + x] = (unsigned char)v;
        op += used + (op[used] == ';');
    }
    ReleaseSRWLockExclusive(&ui_lock);
    for (const char *e = sent_events[slot]; *e; ++e) model_apply(&model, *e);
    if (memcmp(&ui, &model, sizeof model) || hash != model_hash(&model)) {
        if (mismatches++ < 5) LOG("  MISMATCH frame %d: '%s'", n, line);
    }
    return 1;
}

typedef struct { Child *child; int count; } Writer;

static DWORD WINAPI write_frames(void *argument)
{
    Writer *w = argument;
    for (int i = 0; i < w->count; ++i) send_frame(w->child, i);
    return 0;
}

static int session(FILE *report, Child *c)
{
    static double latency[2048];
    int failures = 0;

    LOG("lockstep: 1000 frames, each sent after the previous update");
    for (int i = 0; i < 1000; ++i, ++frame_number) {
        send_frame(c, 0);
        if (!receive_frame(report, c, 0, &latency[i])) return failures + 1;
    }
    log_latency(report, "lockstep", latency, 1000);

    LOG("paced: 600 frames at 60 Hz (10 s)");
    int late = 0;
    double start = now_us();
    for (int i = 0; i < 600; ++i, ++frame_number) {
        double due = start + i * 16666.7;
        while (now_us() < due - 2000) Sleep(1);
        while (now_us() < due) {}
        send_frame(c, 0);
        if (!receive_frame(report, c, 0, &latency[i])) return failures + 1;
        late += now_us() > due + 16666.7;
    }
    log_latency(report, "paced", latency, 600);
    LOG("  updates arriving after the next frame was due: %d of 600", late);
    failures += late > 6;

    LOG("pipelined: 2000 frames written by a second thread without waiting");
    Writer writer = {c, 2000};
    start = now_us();
    HANDLE thread = CreateThread(NULL, 0, write_frames, &writer, 0, NULL);
    int received = 0;
    for (; received < 2000; ++received)
        if (!receive_frame(report, c, received, &latency[received])) break;
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    frame_number += received;
    if (received < 2000) return failures + 1;
    LOG("  %.0f frames/s", 2000 / ((now_us() - start) / 1e6));
    log_latency(report, "pipelined", latency, 2000);

    LOG("%s frames: %d checked against the C model, %d mismatches", mismatches ? "FAIL" : "PASS",
        frame_number, mismatches);
    return failures + (mismatches != 0);
}

static DWORD exit_within(Child *c, DWORD ms, double *took)
{
    double t0 = now_us();
    DWORD code = STILL_ACTIVE;
    if (WaitForSingleObject(c->process, ms) == WAIT_OBJECT_0) GetExitCodeProcess(c->process, &code);
    *took = (now_us() - t0) / 1000;
    return code;
}

static void close_child(Child *c)
{
    if (c->in) CloseHandle(c->in);
    CloseHandle(c->out);
    TerminateProcess(c->process, 98); // no effect once it has exited
    CloseHandle(c->process);
}

typedef HANDLE(WINAPI *CreateJob)(LPSECURITY_ATTRIBUTES, LPCWSTR);
typedef BOOL(WINAPI *SetJob)(HANDLE, JOBOBJECTINFOCLASS, LPVOID, DWORD);
typedef BOOL(WINAPI *AssignJob)(HANDLE, HANDLE);

// A hung child would block read_line forever; ending it ends the stream.
static DWORD WINAPI watchdog(void *process)
{
    if (WaitForSingleObject(process, 120000) == WAIT_TIMEOUT) TerminateProcess(process, 97);
    return 0;
}

int bun_ipc(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir)
{
    int failures = 0;
    double took;
    Child c;
    LOG("bun ipc: package %ls", package_dir);

    // 1. The session, ending with a requested quit.
    if (!start_child(report, &c, package_dir, output_dir, L"session"))
        return LOG("COMPLETE: aborted"), 1;
    HANDLE guard;
    DuplicateHandle(GetCurrentProcess(), c.process, GetCurrentProcess(), &guard, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(NULL, 0, watchdog, guard, 0, NULL));
    if (!wait_ready(report, &c, "session")) return LOG("COMPLETE: aborted"), 1;
    failures += session(report, &c);
    LOG("shutdown by request: sending q");
    double t0 = now_us();
    write_line(&c, "q\n");
    char *bye = read_line(&c);
    unsigned long frames = 0, hash = 0;
    int ok = bye && sscanf(bye, "bye %lu %lu", &frames, &hash) == 2 && (int)frames == frame_number &&
             hash == model_hash(&model);
    LOG("  '%s' after %.1f ms", bye ? bye : "end of stream", (now_us() - t0) / 1000);
    DWORD code = exit_within(&c, 5000, &took);
    LOG("%s shutdown by request: exit code %lu, %.1f ms after bye", ok && code == 0 ? "PASS" : "FAIL",
        code, took);
    failures += !(ok && code == 0);
    close_child(&c);

    // 2. A host that closes the child's stdin, as when it stops sending.
    LOG("shutdown at end of input: starting a second child");
    if (start_child(report, &c, package_dir, output_dir, L"eof") && wait_ready(report, &c, "eof")) {
        CloseHandle(c.in);
        c.in = NULL;
        code = exit_within(&c, 5000, &took);
        LOG("%s shutdown at end of input: exit code %lu after %.1f ms", code == 0 ? "PASS" : "FAIL", code,
            took);
        failures += code != 0;
        close_child(&c);
    } else ++failures;

    // 3. A host that dies: the child belongs to a kill-on-close job object.
    LOG("shutdown with the host: a third child in a kill-on-close job");
    // Resolved at run time, so a console without them fails this check only.
    HMODULE kernel32 = LoadLibraryExW(L"kernel32.dll", NULL, 0);
    CreateJob create_job = kernel32 ? (CreateJob)(void *)GetProcAddress(kernel32, "CreateJobObjectW") : NULL;
    SetJob set_job = kernel32 ? (SetJob)(void *)GetProcAddress(kernel32, "SetInformationJobObject") : NULL;
    AssignJob assign_job =
        kernel32 ? (AssignJob)(void *)GetProcAddress(kernel32, "AssignProcessToJobObject") : NULL;
    HANDLE job = create_job && set_job && assign_job ? create_job(NULL, NULL) : NULL;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !set_job(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)) {
        LOG("FAIL job: cannot create a kill-on-close job (error %lu)", GetLastError());
        ++failures;
    } else if (start_child(report, &c, package_dir, output_dir, L"job")) {
        BOOL assigned = assign_job(job, c.process);
        DWORD error = GetLastError();
        if (assigned && wait_ready(report, &c, "job")) {
            CloseHandle(job);
            job = NULL;
            code = exit_within(&c, 5000, &took);
            LOG("%s shutdown with the host: closing the job ended the child in %.1f ms (code %lu)",
                code != STILL_ACTIVE ? "PASS" : "FAIL", took, code);
            failures += code == STILL_ACTIVE;
        } else {
            LOG("FAIL job: AssignProcessToJobObject error %lu", error);
            ++failures;
        }
        close_child(&c);
    } else ++failures;
    if (job) CloseHandle(job);

    LOG("COMPLETE: %d failed checks", failures);
    return failures;
}
