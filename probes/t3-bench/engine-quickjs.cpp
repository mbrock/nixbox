// QuickJS from react-native-xbox-360, with the React Native port's fixes (see
// default.nix), configured as that port's runtime: one runtime and context,
// 768 KB stack limit, default GC threshold. BENCH_BYTECODE=1 loads bytecode
// that the same QuickJS wrote on Linux (qjs-compile.c).
#include "bench.h"
#include <cmath>
#include <stdexcept>
#include <quickjs.h>

#ifndef BENCH_BYTECODE
#define BENCH_BYTECODE 0
#endif
#if BENCH_BYTECODE
const char engineName[] = "QuickJS " CONFIG_VERSION ", bytecode written on Linux";
const char workloadFile[] = "workload.qbc";
#else
const char engineName[] = "QuickJS " CONFIG_VERSION ", source";
const char workloadFile[] = "workload.js";
#endif

void configureEngine() {}

namespace {
class QuickJS final : public Engine {
public:
    QuickJS()
    {
        rt = JS_NewRuntime();
        // js-runtime.c's DEFAULT_STACK_SIZE_IN_BYTES.
        JS_SetMaxStackSize(rt, 768 * 1024);
        ctx = JS_NewContext(rt);
        if (!ctx) throw std::runtime_error("JS_NewContext failed");
    }
    ~QuickJS() override
    {
        for (JSValue &f : functions) JS_FreeValue(ctx, f);
        JS_FreeValue(ctx, script);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }

    void compile(std::vector<uint8_t> bytes) override
    {
#if BENCH_BYTECODE
        script = JS_ReadObject(ctx, bytes.data(), bytes.size(), JS_READ_OBJ_BYTECODE);
#else
        bytes.push_back(0); // JS_Eval wants a terminated buffer
        script = JS_Eval(ctx, reinterpret_cast<const char *>(bytes.data()), bytes.size() - 1,
                         "workload.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
#endif
        if (JS_IsException(script)) script = JS_UNDEFINED, fail("compile/load");
    }

    void run() override
    {
        JSValue result = JS_EvalFunction(ctx, script); // takes the function
        script = JS_UNDEFINED;
        if (JS_IsException(result)) fail("top level");
        JS_FreeValue(ctx, result);
    }

    BenchInfo info() override
    {
        JSValue global = JS_GetGlobalObject(ctx);
        const char *names[] = {"benchInit", "benchSwitch", "benchUpdate"};
        for (int i = 0; i < 3; ++i) {
            functions[i] = JS_GetPropertyStr(ctx, global, names[i]);
            if (!JS_IsFunction(ctx, functions[i]))
                throw std::runtime_error(std::string{names[i]} + " is not a function");
        }
        JSValue info = JS_GetPropertyStr(ctx, global, "benchInfo");
        JSValue expected = JS_GetPropertyStr(ctx, info, "expected");
        BenchInfo result;
        result.switches = int(u32(info, "switches"));
        result.updates = int(u32(info, "updates"));
        result.init = u32(expected, "init");
        result.switchFold = u32(expected, "switches");
        result.updateFold = u32(expected, "updates");
        JS_FreeValue(ctx, expected);
        JS_FreeValue(ctx, info);
        JS_FreeValue(ctx, global);
        return result;
    }

    uint32_t call(Function function, uint32_t index) override
    {
        JSValue argument = JS_NewUint32(ctx, index);
        JSValue result = JS_Call(ctx, functions[function], JS_UNDEFINED, function == Init ? 0 : 1, &argument);
        if (JS_IsException(result)) fail("call");
        return take(result, "result");
    }

    std::string heap() override
    {
        JSMemoryUsage usage;
        JS_ComputeMemoryUsage(rt, &usage);
        char text[160];
        std::snprintf(text, sizeof text, "%lld KB malloc'd, %lld KB in use, %lld objects",
                      (long long)usage.malloc_size / 1024, (long long)usage.memory_used_size / 1024,
                      (long long)usage.obj_count);
        return text;
    }

private:
    JSRuntime *rt;
    JSContext *ctx;
    JSValue functions[3] = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED};
    JSValue script = JS_UNDEFINED;

    uint32_t u32(JSValue object, const char *name)
    {
        return take(JS_GetPropertyStr(ctx, object, name), name);
    }
    // Frees `value` and returns it if it is an integer in uint32 range.
    uint32_t take(JSValue value, const char *what)
    {
        double number = NAN;
        if (JS_IsNumber(value)) JS_ToFloat64(ctx, &number, value);
        JS_FreeValue(ctx, value);
        if (!(number >= 0 && number <= 4294967295.0 && number == std::floor(number)))
            throw std::runtime_error(std::string{what} + " is not a uint32");
        return uint32_t(number);
    }
    [[noreturn]] void fail(const char *where)
    {
        JSValue error = JS_GetException(ctx);
        std::string message = std::string{where} + ": ";
        if (const char *text = JS_ToCString(ctx, error)) message += text, JS_FreeCString(ctx, text);
        JSValue stack = JS_GetPropertyStr(ctx, error, "stack");
        if (const char *text = JS_IsString(stack) ? JS_ToCString(ctx, stack) : nullptr)
            message += std::string{"\n"} + text, JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, stack);
        JS_FreeValue(ctx, error);
        throw std::runtime_error(message);
    }
};
} // namespace

std::unique_ptr<Engine> makeEngine() { return std::make_unique<QuickJS>(); }
