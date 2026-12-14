// Runs Linux-compiled Hermes bytecode on the Xbox and reports each check.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#define NOMINMAX
#include <windows.h>
#include <hermes/hermes.h>
#include <jsi/instrumentation.h>
#include <jsi/jsi.h>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace jsi = facebook::jsi;
namespace fbh = facebook::hermes;

struct Report {
    std::vector<std::string> lines;
    int checks = 0, failed = 0;
    std::string path;
    void add(const std::string &line) {
        lines.push_back(line);
        std::ofstream file{path, std::ios::app};
        file << line << '\n';
    }
    void check(const std::string &name, bool ok) {
        ++checks;
        if (!ok) ++failed;
        add((ok ? "PASS " : "FAIL ") + name);
    }
};

class Bytes : public jsi::Buffer {
public:
    explicit Bytes(std::vector<uint8_t> data) : data_(std::move(data)) {}
    size_t size() const override { return data_.size(); }
    const uint8_t *data() const override { return data_.data(); }
private:
    std::vector<uint8_t> data_;
};

static jsi::Function hostFunction(jsi::Runtime &rt, const char *name, unsigned count,
                                  jsi::HostFunctionType body)
{
    return jsi::Function::createFromHostFunction(
        rt, jsi::PropNameID::forAscii(rt, name), count, std::move(body));
}

static void installBindings(jsi::Runtime &rt, Report &report)
{
    jsi::Object xbox{rt};
    xbox.setProperty(rt, "report", hostFunction(rt, "report", 2,
        [&report](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args, size_t) {
            report.check(args[0].asString(rt).utf8(rt), args[1].getBool());
            return jsi::Value::undefined();
        }));
    xbox.setProperty(rt, "add", hostFunction(rt, "add", 2,
        [](jsi::Runtime &, const jsi::Value &, const jsi::Value *args, size_t) {
            return jsi::Value(args[0].asNumber() + args[1].asNumber());
        }));
    // Calls the JS callback once per element and sums what it returns.
    xbox.setProperty(rt, "each", hostFunction(rt, "each", 2,
        [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args, size_t) {
            jsi::Array items = args[0].asObject(rt).asArray(rt);
            jsi::Function callback = args[1].asObject(rt).asFunction(rt);
            double sum = 0;
            for (size_t i = 0; i < items.size(rt); ++i)
                sum += callback.call(rt, items.getValueAtIndex(rt, i),
                                     static_cast<double>(i)).asNumber();
            return jsi::Value(sum);
        }));
    rt.global().setProperty(rt, "xbox", std::move(xbox));
}

static std::unique_ptr<fbh::HermesRuntime> runProbe(Report &report, const std::string &base)
{
    auto *root = jsi::castInterface<fbh::IHermesRootAPI>(fbh::makeHermesRootAPI());
    std::ifstream file{base + "probe.hbc", std::ios::binary};
    std::vector<uint8_t> bytecode{std::istreambuf_iterator<char>{file}, {}};
    uint32_t fileVersion = 0;
    if (bytecode.size() >= 12) std::memcpy(&fileVersion, bytecode.data() + 8, 4);
    report.add("VM bytecode version " + std::to_string(root->getBytecodeVersion()) +
               ", probe.hbc version " + std::to_string(fileVersion) + ", " +
               std::to_string(bytecode.size()) + " bytes");
    std::string problem;
    report.check("Linux hermesc output is valid bytecode for this VM",
                 root->isHermesBytecode(bytecode.data(), bytecode.size()) &&
                 root->hermesBytecodeSanityCheck(bytecode.data(), bytecode.size(), &problem) &&
                 fileVersion == root->getBytecodeVersion());
    if (!problem.empty()) report.add("  " + problem);

    auto runtime = fbh::makeHermesRuntime(
        ::hermes::vm::RuntimeConfig::Builder().withMicrotaskQueue(true).build());
    jsi::Runtime &rt = *runtime;
    installBindings(rt, report);
    try {
        rt.evaluateJavaScript(std::make_shared<Bytes>(std::move(bytecode)), "probe.hbc");
        rt.drainMicrotasks();
    } catch (const jsi::JSIException &error) {
        report.check(std::string{"probe.hbc ran: "} + error.what(), false);
    }

    // The VM includes the source compiler too: evaluate text on the console.
    try {
        auto value = rt.evaluateJavaScript(std::make_shared<jsi::StringBuffer>(
            "[1, 2, 3].map(x => xbox.add(x, x)).join('+')"), "inline.js");
        report.check("Source compiled and run on the console",
                     value.asString(rt).utf8(rt) == "2+4+6");
    } catch (const jsi::JSIException &error) {
        report.check(std::string{"Source compiled and run: "} + error.what(), false);
    }
    try {
        rt.evaluateJavaScript(std::make_shared<jsi::StringBuffer>(
            "throw new RangeError('from JS')"), "throw.js");
        report.check("JS exception reaches C++ as jsi::JSError", false);
    } catch (const jsi::JSError &error) {
        report.check("JS exception reaches C++ as jsi::JSError",
                     error.getMessage() == "from JS");
    }
    rt.instrumentation().collectGarbage("probe");
    auto heap = rt.instrumentation().getHeapInfo(false);
    report.add("Heap after full GC: " + std::to_string(heap["hermes_allocatedBytes"] / 1024) +
               " KB allocated, " + std::to_string(heap["hermes_heapSize"] / 1024) + " KB heap");
    report.add("COMPLETE: " + std::to_string(report.checks) + " checks, " +
               std::to_string(report.failed) + " failed");
    return runtime;
}

static int app_main(int, char **)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("Hermes on Xbox", 1920, 1080,
            SDL_WINDOW_FULLSCREEN, &window, &renderer)) return 1;
    SDL_SetRenderVSync(renderer, 1);
    char *pref = SDL_GetPrefPath("nixbox", "hermes-probe");
    const char *base = SDL_GetBasePath();
    if (!pref || !base) return 1;
    Report report;
    report.path = std::string{pref} + "report.txt";
    SDL_free(pref);
    // Clear any old result so a failed relaunch cannot display a stale PASS.
    std::ofstream{report.path, std::ios::trunc} << "Starting Hermes\n";
    auto runtime = runProbe(report, base);
    jsi::Runtime &rt = *runtime;
    jsi::Function frameText = rt.global().getPropertyAsFunction(rt, "frameText");

    for (uint64_t frame = 0;; ++frame) {
        SDL_Event event;
        bool running = true;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT) running = false;
        if (!running) break;
        SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.06f, 0.09f, 1);
        SDL_RenderClear(renderer);
        SDL_SetRenderScale(renderer, 2, 2);
        SDL_SetRenderDrawColorFloat(renderer, 0.4f, 0.8f, 1, 1);
        SDL_RenderDebugText(renderer, 24, 20, "Hermes on Xbox / bytecode from Linux");
        SDL_SetRenderScale(renderer, 1.5f, 1.5f);
        int row = 0;
        for (auto &line : report.lines) {
            if (line.starts_with("PASS ")) SDL_SetRenderDrawColorFloat(renderer, 0.45f, 0.9f, 0.65f, 1);
            else if (line.starts_with("FAIL ")) SDL_SetRenderDrawColorFloat(renderer, 1, 0.4f, 0.35f, 1);
            else SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
            SDL_RenderDebugText(renderer, 32, 64 + row++ * 24, line.c_str());
        }
        std::string text = frameText.call(rt, static_cast<double>(frame)).asString(rt).utf8(rt);
        SDL_SetRenderDrawColorFloat(renderer, 0.95f, 0.8f, 0.4f, 1);
        SDL_RenderDebugText(renderer, 32, 64 + (row + 1) * 24, text.c_str());
        SDL_SetRenderScale(renderer, 1, 1);
        SDL_RenderPresent(renderer);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    return SDL_RunApp(0, nullptr, app_main, nullptr);
}
