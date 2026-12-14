// The engine-neutral part of the T3 benchmark: what each engine provides,
// and the runner that times and validates the workload's calls.
#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

struct BenchInfo {
    int switches = 0, updates = 0;
    uint32_t init = 0, switchFold = 0, updateFold = 0;
};

// One fresh engine instance. Errors, including JavaScript exceptions and
// calls that do not return a uint32, are thrown as std::runtime_error.
class Engine {
public:
    enum Function { Init, Switch, Update };
    virtual ~Engine() = default;
    // Compiles the workload file's bytes (script text), or loads them
    // (bytecode variants), without running anything. Engines that cannot
    // separate the two do nothing here.
    virtual void compile(std::vector<uint8_t> bytes) = 0;
    // Runs the compiled script's top level, which builds the workload's data
    // and defines the bench globals.
    virtual void run() = 0;
    // Reads benchInfo and looks up the three functions once, so that a timed
    // call does not include a global lookup.
    virtual BenchInfo info() = 0;
    virtual uint32_t call(Function function, uint32_t index) = 0;
    // Heap statistics after the run, or an empty string.
    virtual std::string heap() { return {}; }
};

std::unique_ptr<Engine> makeEngine();
// Set once per process, before the first engine (JSC reads options then).
void configureEngine();
extern const char engineName[];
extern const char workloadFile[];

// Runs the workload `runs` times, each in a fresh engine, writing the report
// to `report` and every timed sample to `samples` (CSV; may be null).
// `say` receives every report line as it is written. Returns failed checks.
int runBench(FILE *report, FILE *samples, const std::string &dir, int runs,
             void (*say)(const std::string &) = nullptr);
