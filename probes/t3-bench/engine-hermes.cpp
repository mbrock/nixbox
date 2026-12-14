// Hermes through JSI, as React Native embeds it: the static VM from
// probes/hermes/hermes.nix with its default runtime configuration.
// BENCH_BYTECODE=1 loads `hermesc -O` output from Linux; 0 gives the VM the
// script text, which its own compiler compiles on the console.
#include "bench.h"
#include <cmath>
#include <optional>
#include <stdexcept>
#include <hermes/hermes.h>
#include <jsi/instrumentation.h>
#include <jsi/jsi.h>

namespace jsi = facebook::jsi;
namespace fbh = facebook::hermes;

#ifndef BENCH_BYTECODE
#define BENCH_BYTECODE 0
#endif
#if BENCH_BYTECODE
const char engineName[] = "Hermes 260318099.0.9, hermesc -O bytecode from Linux";
const char workloadFile[] = "workload.hbc";
#else
const char engineName[] = "Hermes 260318099.0.9, source compiled on the console";
const char workloadFile[] = "workload.js";
#endif

void configureEngine() {}

namespace {
class Bytes final : public jsi::Buffer {
public:
    explicit Bytes(std::vector<uint8_t> data) : data_(std::move(data)) {}
    size_t size() const override { return data_.size(); }
    const uint8_t *data() const override { return data_.data(); }
private:
    std::vector<uint8_t> data_;
};

class Hermes final : public Engine {
public:
    Hermes() : runtime(fbh::makeHermesRuntime()), rt(*runtime) {}
    ~Hermes() override
    {
        functions.clear(); // jsi values must go before their runtime
        prepared.reset();
    }

    void compile(std::vector<uint8_t> bytes) override
    {
#if BENCH_BYTECODE
        auto *root = jsi::castInterface<fbh::IHermesRootAPI>(fbh::makeHermesRootAPI());
        std::string problem;
        if (!root->isHermesBytecode(bytes.data(), bytes.size()) ||
            !root->hermesBytecodeSanityCheck(bytes.data(), bytes.size(), &problem))
            throw std::runtime_error("workload.hbc is not valid bytecode for this VM: " + problem);
#endif
        guard([&] { prepared = rt.prepareJavaScript(std::make_shared<Bytes>(std::move(bytes)), workloadFile); });
    }

    void run() override
    {
        guard([&] { rt.evaluatePreparedJavaScript(prepared); });
        prepared.reset();
    }

    BenchInfo info() override
    {
        BenchInfo result;
        guard([&] {
            for (const char *name : {"benchInit", "benchSwitch", "benchUpdate"})
                functions.push_back(rt.global().getPropertyAsFunction(rt, name));
            jsi::Object info = rt.global().getPropertyAsObject(rt, "benchInfo");
            jsi::Object expected = info.getPropertyAsObject(rt, "expected");
            result.switches = int(u32(info.getProperty(rt, "switches"), "switches"));
            result.updates = int(u32(info.getProperty(rt, "updates"), "updates"));
            result.init = u32(expected.getProperty(rt, "init"), "init");
            result.switchFold = u32(expected.getProperty(rt, "switches"), "switches");
            result.updateFold = u32(expected.getProperty(rt, "updates"), "updates");
        });
        return result;
    }

    uint32_t call(Function function, uint32_t index) override
    {
        uint32_t result = 0;
        guard([&] {
            jsi::Value value = function == Init ? functions[Init].call(rt)
                                                : functions[function].call(rt, double(index));
            result = u32(value, "result");
        });
        return result;
    }

    std::string heap() override
    {
        auto info = rt.instrumentation().getHeapInfo(false);
        char text[240];
        std::snprintf(text, sizeof text,
                      "%lld KB allocated, %lld KB heap, peak %lld KB; GC young %lld (max pause %lld ms), "
                      "full %lld (max pause %lld ms)",
                      (long long)info["hermes_allocatedBytes"] / 1024, (long long)info["hermes_heapSize"] / 1024,
                      (long long)info["hermes_peakAllocatedBytes"] / 1024, (long long)info["hermes_yg_numCollections"],
                      (long long)info["hermes_yg_maxPause"], (long long)info["hermes_full_numCollections"],
                      (long long)info["hermes_full_maxPause"]);
        return text;
    }

private:
    std::unique_ptr<fbh::HermesRuntime> runtime;
    jsi::Runtime &rt;
    std::vector<jsi::Function> functions;
    std::shared_ptr<const jsi::PreparedJavaScript> prepared;

    static uint32_t u32(const jsi::Value &value, const char *what)
    {
        const double number = value.isNumber() ? value.getNumber() : NAN;
        if (!(number >= 0 && number <= 4294967295.0 && number == std::floor(number)))
            throw std::runtime_error(std::string{what} + " is not a uint32");
        return uint32_t(number);
    }
    template <typename F> static void guard(F &&body)
    {
        try {
            body();
        } catch (const jsi::JSError &error) {
            throw std::runtime_error(error.getMessage() + "\n" + error.getStack());
        } catch (const jsi::JSIException &error) {
            throw std::runtime_error(error.what());
        }
    }
};
} // namespace

std::unique_ptr<Engine> makeEngine() { return std::make_unique<Hermes>(); }
