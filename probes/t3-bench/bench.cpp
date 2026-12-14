// Times and validates the T3 workload: benchInit, then benchSwitch(0..S-1),
// then benchUpdate(0..U-1), in one fresh evaluation per run. The statistics
// match the Bun harness (probes/bun/t3.c) so the engines compare directly.
#include "bench.h"
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <exception>
#include <fstream>
#include <iterator>

namespace {
using Clock = std::chrono::steady_clock;
constexpr double budgetMs = 16.67;

double since(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

uint32_t fold(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }

struct Out {
    FILE *report;
    void (*say)(const std::string &);
    int failed = 0;
    void line(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        char text[512];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        std::fprintf(report, "%s\n", text);
        std::fflush(report);
        if (say) say(text);
    }
    void check(bool ok, const std::string &what)
    {
        if (!ok) ++failed;
        line("%s %s", ok ? "PASS" : "FAIL", what.c_str());
    }
};

// Sorted samples, picked by index without interpolation, as the Bun harness
// does: median ms[n/2], p95 ms[min(n*95/100, n-1)], max ms[n-1].
void stats(Out &out, const char *label, std::vector<double> ms)
{
    std::sort(ms.begin(), ms.end());
    const size_t n = ms.size();
    if (!n) return;
    const int over = int(std::count_if(ms.begin(), ms.end(), [](double v) { return v > budgetMs; }));
    out.line("%-8s n %-5zu median %8.3f  p95 %8.3f  max %8.3f ms  over 16.67 ms: %d",
             label, n, ms[n / 2], ms[std::min(n * 95 / 100, n - 1)], ms[n - 1], over);
}

std::string num(uint32_t v)
{
    char text[16];
    std::snprintf(text, sizeof text, "%u", v);
    return text;
}
} // namespace

int runBench(FILE *report, FILE *samples, const std::string &dir, int runs,
             void (*say)(const std::string &))
{
    Out out{report, say};
    out.line("T3 Code workload on %s", engineName);
    if (samples) std::fprintf(samples, "run,phase,index,ms\n");
    configureEngine();
    uint32_t first[3] = {};
    for (int run = 1; run <= runs; ++run) {
        out.line("-- run %d of %d (fresh engine)", run, runs);
        try {
            auto start = Clock::now();
            auto engine = makeEngine();
            const double create = since(start);

            start = Clock::now();
            std::ifstream file{dir + workloadFile, std::ios::binary};
            std::vector<uint8_t> bytes{std::istreambuf_iterator<char>{file}, {}};
            const double read = since(start);
            if (bytes.empty()) throw std::runtime_error(std::string{"cannot read "} + workloadFile);
            const size_t size = bytes.size();

            start = Clock::now();
            engine->compile(std::move(bytes));
            const double compile = since(start);
            start = Clock::now();
            engine->run();
            const double topLevel = since(start);
            const BenchInfo info = engine->info();

            start = Clock::now();
            const uint32_t init = engine->call(Engine::Init, 0);
            const double initMs = since(start);
            out.line("engine %.2f ms, read %.2f ms (%zu bytes), compile/load %.2f ms, top level %.2f ms, "
                     "init %.2f ms; ready after %.2f ms",
                     create, read, size, compile, topLevel, initMs, create + read + compile + topLevel + initMs);
            if (samples)
                std::fprintf(samples, "%d,engine,0,%.4f\n%d,read,0,%.4f\n%d,compile,0,%.4f\n%d,toplevel,0,%.4f\n",
                             run, create, run, read, run, compile, run, topLevel);
            if (samples) std::fprintf(samples, "%d,init,0,%.4f\n", run, initMs);

            std::vector<double> times;
            uint32_t switchFold = 2166136261u;
            for (int i = 0; i < info.switches; ++i) {
                start = Clock::now();
                const uint32_t v = engine->call(Engine::Switch, uint32_t(i));
                times.push_back(since(start));
                switchFold = fold(switchFold, v);
                if (samples) std::fprintf(samples, "%d,switch,%d,%.4f\n", run, i, times.back());
            }
            stats(out, "switch", times);

            times.clear();
            uint32_t updateFold = 2166136261u;
            for (int i = 0; i < info.updates; ++i) {
                start = Clock::now();
                const uint32_t v = engine->call(Engine::Update, uint32_t(i));
                times.push_back(since(start));
                updateFold = fold(updateFold, v);
                if (samples) std::fprintf(samples, "%d,update,%d,%.4f\n", run, i, times.back());
            }
            stats(out, "update", times);
            if (samples) std::fflush(samples);

            out.check(init == info.init, "init " + num(init) + ", expected " + num(info.init));
            out.check(info.switches > 0 && switchFold == info.switchFold,
                      std::to_string(info.switches) + " switches fold " + num(switchFold) +
                      ", expected " + num(info.switchFold));
            out.check(info.updates > 0 && updateFold == info.updateFold,
                      std::to_string(info.updates) + " updates fold " + num(updateFold) +
                      ", expected " + num(info.updateFold));
            const uint32_t these[3] = {init, switchFold, updateFold};
            if (run == 1) std::copy(these, these + 3, first);
            else out.check(std::equal(these, these + 3, first), "same checksums as run 1");
            const std::string heap = engine->heap();
            if (!heap.empty()) out.line("heap: %s", heap.c_str());

            start = Clock::now();
            engine.reset();
            out.line("teardown %.2f ms", since(start));
        } catch (const std::exception &error) {
            out.check(false, "run " + std::to_string(run) + ": " + error.what());
        }
    }
    out.line("COMPLETE: %d failed checks", out.failed);
    return out.failed;
}
