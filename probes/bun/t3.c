// The shared T3 Code workload in Bun on Xbox: four fresh bun.exe children
// each evaluate t3-workload.js and make the contract's calls in order,
// benchInit, every benchSwitch, every benchUpdate, one per stdin line. The
// first three send each call as soon as the last result arrives; the fourth
// sends each switch and update at the start of its own 60 Hz frame.
// Each call is timed twice: inside Bun around the call alone, and by the host
// from writing the command to reading the result, which adds the pipe.
// Checksums are folded here and compared with benchInfo.expected.
#include "child.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "probe.h"

#define LOG(...) (fprintf(report, __VA_ARGS__), fputc('\n', report), fflush(report))
#define RUNS 4 // three lockstep runs, then one paced at 60 Hz
#define PACED_RUN 3
#define FRAME_US 16666.7
#define BUDGET_MS 16.67

static uint32_t fold(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }

// One call: its value, Bun's own time and the host's round trip, in ms.
static int call(FILE *report, Child *c, const char *command, uint32_t *value, double *bun_ms,
                double *host_ms)
{
    double t0 = now_us();
    write_line(c, command);
    char *line = read_line(c);
    *host_ms = (now_us() - t0) / 1000;
    unsigned long v;
    if (!line || sscanf(line, "r %lu %lf", &v, bun_ms) != 2) {
        LOG("FAIL '%.*s': %.300s", (int)strcspn(command, "\n"), command, line ? line : "end of stream");
        return 0;
    }
    *value = (uint32_t)v;
    return 1;
}

static void stats(FILE *report, const char *name, double *ms, int n)
{
    if (!n) return;
    int over = 0;
    for (int i = 0; i < n; ++i) over += ms[i] > BUDGET_MS;
    qsort(ms, n, sizeof *ms, compare_double);
    LOG("    %-14s n %-5d median %8.3f  p95 %8.3f  max %8.3f ms  over 16.67 ms: %d", name, n, ms[n / 2],
        ms[(n * 95) / 100 < n ? (n * 95) / 100 : n - 1], ms[n - 1], over);
}

// Paced runs issue each switch and update at the start of its own 60 Hz frame.
static double next_frame;
static int late;
static void wait_for_frame(int paced)
{
    if (!paced) return;
    while (now_us() < next_frame - 2000) Sleep(1);
    while (now_us() < next_frame) {}
}
static void end_frame(int paced)
{
    if (!paced) return;
    late += now_us() > next_frame + FRAME_US; // the result missed the next frame's start
    next_frame += FRAME_US;
}

static DWORD WINAPI long_watchdog(void *process)
{
    if (WaitForSingleObject(process, 900000) == WAIT_TIMEOUT) TerminateProcess(process, 97);
    CloseHandle(process);
    return 0;
}

static int run(FILE *report, int r, const wchar_t *package_dir, const wchar_t *output_dir,
               uint32_t sums[3])
{
    Child c;
    wchar_t label[16];
    swprintf(label, 16, L"t3-%d", r);
    const int paced = r == PACED_RUN;
    char name[40];
    sprintf(name, paced ? "run %d (paced at 60 Hz)" : "run %d", r + 1);
    if (!start_child(report, &c, package_dir, output_dir, label, L"t3-driver.js")) return 1;
    HANDLE guard;
    DuplicateHandle(GetCurrentProcess(), c.process, GetCurrentProcess(), &guard, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(NULL, 0, long_watchdog, guard, 0, NULL));
    if (!wait_ready(report, &c, name)) return close_child(&c), 1;

    // Evaluation, timed by Bun around eval and by the host around the command.
    char command[2 * MAX_PATH + 16];
    int length = sprintf(command, "load ");
    length += WideCharToMultiByte(CP_UTF8, 0, package_dir, -1, command + length, MAX_PATH * 2, NULL, NULL) - 1;
    strcpy(command + length, "t3-workload.js\n");
    double t0 = now_us();
    write_line(&c, command);
    char *line = read_line(&c);
    double load_host = (now_us() - t0) / 1000, load_bun;
    int switches, updates;
    long long expected[3];
    unsigned long seed;
    if (!line || sscanf(line, "loaded %lf %d %d %lld %lld %lld %lu", &load_bun, &switches, &updates,
                        &expected[0], &expected[1], &expected[2], &seed) != 7) {
        LOG("FAIL %s: workload did not load: %.400s", name, line ? line : "end of stream");
        return close_child(&c), 1;
    }
    LOG("  %s: evaluation %.1f ms in Bun, %.1f ms with the pipe; %d switches, %d updates, seed %lu", name,
        load_bun, load_host, switches, updates, seed);

    double *bun_ms = malloc(sizeof(double) * (switches + updates + 1));
    double *host_ms = malloc(sizeof(double) * (switches + updates + 1));
    uint32_t value;
    int failures = 0, ok = call(report, &c, "i\n", &value, &bun_ms[0], &host_ms[0]);
    sums[0] = value;
    if (ok) LOG("    init %.3f ms in Bun, %.3f ms with the pipe", bun_ms[0], host_ms[0]);
    sums[1] = sums[2] = 2166136261u;
    late = 0;
    next_frame = now_us() + FRAME_US;
    for (int i = 0; ok && i < switches; ++i) {
        sprintf(command, "s %d\n", i);
        wait_for_frame(paced);
        ok = call(report, &c, command, &value, &bun_ms[i], &host_ms[i]);
        end_frame(paced);
        sums[1] = fold(sums[1], value);
    }
    if (ok) {
        stats(report, "switch (Bun)", bun_ms, switches);
        stats(report, "switch (+pipe)", host_ms, switches);
    }
    for (int i = 0; ok && i < updates; ++i) {
        sprintf(command, "u %d\n", i);
        wait_for_frame(paced);
        ok = call(report, &c, command, &value, &bun_ms[i], &host_ms[i]);
        end_frame(paced);
        sums[2] = fold(sums[2], value);
    }
    if (ok) {
        stats(report, "update (Bun)", bun_ms, updates);
        stats(report, "update (+pipe)", host_ms, updates);
    }
    if (ok && paced) LOG("    results arriving after the next frame had started: %d of %d", late, switches + updates);
    free(bun_ms);
    free(host_ms);
    failures += !ok;

    const char *phase[3] = {"init", "switches", "updates"};
    for (int k = 0; ok && k < 3; ++k) {
        int match = expected[k] == (long long)sums[k];
        LOG("    %s checksum %s: %lu, expected %lld", match ? "PASS" : "FAIL", phase[k],
            (unsigned long)sums[k], expected[k]);
        failures += !match;
    }

    write_line(&c, "q\n");
    line = read_line(&c);
    double took;
    DWORD code = exit_within(&c, 5000, &took);
    int clean = line && !strcmp(line, "bye") && code == 0;
    LOG("    %s exit: code %lu, %.1f ms after bye", clean ? "PASS" : "FAIL", code, took);
    failures += !clean;
    close_child(&c);
    return failures;
}

int bun_t3(FILE *report, const wchar_t *package_dir, const wchar_t *output_dir)
{
    LOG("bun t3: package %ls", package_dir);
    int failures = 0;
    uint32_t sums[RUNS][3];
    for (int r = 0; r < RUNS; ++r) failures += run(report, r, package_dir, output_dir, sums[r]);
    for (int r = 1; r < RUNS; ++r)
        if (memcmp(sums[r], sums[0], sizeof sums[0])) {
            LOG("FAIL run %d's checksums differ from run 1's", r + 1);
            ++failures;
        }
    LOG("COMPLETE: %d failed checks", failures);
    return failures;
}
