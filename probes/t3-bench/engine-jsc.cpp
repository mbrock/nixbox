// JavaScriptCore through its C API, from the prebuilt archive Bun pins, with
// the JSC probe's shims (probes/jsc). BENCH_JIT=0 sets JSC_useJIT=false.
#define JS_NO_EXPORT 1
#include "bench.h"
#include <JavaScriptCore/JavaScript.h>
#include <cmath>
#include <stdexcept>

extern "C" int _putenv(const char *);
namespace JSC {
class JSGlobalObject;
// See probes/jsc/probe.cpp: Bun's fork releases contexts without the API
// lock, so the last release happens inside a holder.
class JSLockHolder {
public:
    explicit JSLockHolder(JSGlobalObject *);
    ~JSLockHolder();
private:
    void *m_vm;
};
} // namespace JSC

#ifndef BENCH_JIT
#define BENCH_JIT 1
#endif
#if BENCH_JIT
const char engineName[] = "JavaScriptCore a0970ba0 (Bun's prebuilt), JIT";
#else
const char engineName[] = "JavaScriptCore a0970ba0 (Bun's prebuilt), JSC_useJIT=false";
#endif
const char workloadFile[] = "workload.js";

void configureEngine()
{
    // bmalloc's system-heap mode and JSC options are read once, before the
    // first VM (see probes/jsc/README.md).
    _putenv("Malloc=1");
    if (!BENCH_JIT) _putenv("JSC_useJIT=false");
}

namespace {
class String {
public:
    explicit String(const char *text) : ref(JSStringCreateWithUTF8CString(text)) {}
    ~String() { JSStringRelease(ref); }
    operator JSStringRef() const { return ref; }
private:
    JSStringRef ref;
};

class JavaScriptCore final : public Engine {
public:
    JavaScriptCore() : ctx(JSGlobalContextCreate(nullptr))
    {
        if (!ctx) throw std::runtime_error("JSGlobalContextCreate failed");
    }
    ~JavaScriptCore() override
    {
        for (JSObjectRef f : functions) if (f) JSValueUnprotect(ctx, f);
        JSC::JSLockHolder lock{reinterpret_cast<JSC::JSGlobalObject *>(ctx)};
        JSGlobalContextRelease(ctx);
    }

    // The C API has no compile-only entry point, so compile only keeps the
    // text and the whole evaluation is counted as the top level.
    void compile(std::vector<uint8_t> bytes) override
    {
        source = std::move(bytes);
        source.push_back(0);
    }

    void run() override
    {
        String script{reinterpret_cast<const char *>(source.data())};
        String url{"workload.js"};
        JSValueRef exception = nullptr;
        JSEvaluateScript(ctx, script, nullptr, url, 1, &exception);
        if (exception) fail("evaluation", exception);
    }

    BenchInfo info() override
    {
        JSObjectRef global = JSContextGetGlobalObject(ctx);
        const char *names[] = {"benchInit", "benchSwitch", "benchUpdate"};
        for (int i = 0; i < 3; ++i) {
            JSValueRef value = get(global, names[i]);
            if (!JSValueIsObject(ctx, value) || !JSObjectIsFunction(ctx, (JSObjectRef)value))
                throw std::runtime_error(std::string{names[i]} + " is not a function");
            functions[i] = (JSObjectRef)value;
            JSValueProtect(ctx, functions[i]);
        }
        JSObjectRef info = object(get(global, "benchInfo"), "benchInfo");
        JSObjectRef expected = object(get(info, "expected"), "benchInfo.expected");
        BenchInfo result;
        result.switches = int(u32(get(info, "switches"), "switches"));
        result.updates = int(u32(get(info, "updates"), "updates"));
        result.init = u32(get(expected, "init"), "init");
        result.switchFold = u32(get(expected, "switches"), "switches");
        result.updateFold = u32(get(expected, "updates"), "updates");
        return result;
    }

    uint32_t call(Function function, uint32_t index) override
    {
        JSValueRef argument = JSValueMakeNumber(ctx, index);
        JSValueRef exception = nullptr;
        JSValueRef result = JSObjectCallAsFunction(ctx, functions[function], nullptr,
                                                   function == Init ? 0 : 1, &argument, &exception);
        if (exception) fail("call", exception);
        return u32(result, "result");
    }

private:
    JSGlobalContextRef ctx;
    JSObjectRef functions[3] = {};
    std::vector<uint8_t> source;

    JSValueRef get(JSObjectRef object, const char *name)
    {
        JSValueRef exception = nullptr;
        JSValueRef value = JSObjectGetProperty(ctx, object, String{name}, &exception);
        if (exception) fail(name, exception);
        return value;
    }
    JSObjectRef object(JSValueRef value, const char *what)
    {
        if (!JSValueIsObject(ctx, value)) throw std::runtime_error(std::string{what} + " is not an object");
        return (JSObjectRef)value;
    }
    uint32_t u32(JSValueRef value, const char *what)
    {
        const double number = JSValueIsNumber(ctx, value) ? JSValueToNumber(ctx, value, nullptr) : NAN;
        if (!(number >= 0 && number <= 4294967295.0 && number == std::floor(number)))
            throw std::runtime_error(std::string{what} + " is not a uint32");
        return uint32_t(number);
    }
    std::string text(JSValueRef value)
    {
        JSStringRef string = JSValueToStringCopy(ctx, value, nullptr);
        if (!string) return "<unconvertible>";
        std::string result(JSStringGetMaximumUTF8CStringSize(string), '\0');
        result.resize(JSStringGetUTF8CString(string, result.data(), result.size()) - 1);
        JSStringRelease(string);
        return result;
    }
    [[noreturn]] void fail(const char *where, JSValueRef exception)
    {
        std::string message = std::string{where} + ": " + text(exception);
        if (JSValueIsObject(ctx, exception))
            message += "\n" + text(get((JSObjectRef)exception, "stack"));
        throw std::runtime_error(message);
    }
};
} // namespace

std::unique_ptr<Engine> makeEngine() { return std::make_unique<JavaScriptCore>(); }
