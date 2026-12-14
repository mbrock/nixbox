// Embedded JavaScriptCore checks through the public C API, plus two JSC
// internals that show whether the JIT allocated executable memory.
#define JS_NO_EXPORT 1
#include <JavaScriptCore/JavaScript.h>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" int _putenv(const char *);
namespace WTF {
void setDataFile(const char *);
}
namespace JSC {
class JSGlobalObject;
// Bun's WebKit drops the API lock from JSGlobalContextRelease, since Bun holds
// it all the time. Releasing the last context inside a holder destroys the VM
// under the lock, with heap access, as upstream JSC does (see the README).
class JSLockHolder {
public:
    explicit JSLockHolder(JSGlobalObject *);
    ~JSLockHolder();

private:
    void *m_vm; // RefPtr<VM>
};
class ExecutableAllocator {
public:
    static ExecutableAllocator &singleton();
    bool isValid() const;
    static size_t committedByteCount();
    static size_t allocatedByteCount();
};
} // namespace JSC

namespace {
FILE *out;
int failures;

void line(const char *format, ...) __attribute__((format(printf, 1, 2)));
void line(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vfprintf(out, format, args);
    va_end(args);
    std::fputc('\n', out);
    std::fflush(out);
}

void check(bool ok, const std::string &what)
{
    if (!ok) ++failures;
    line("%s %s", ok ? "PASS" : "FAIL", what.c_str());
}

std::string text(JSContextRef ctx, JSValueRef value)
{
    if (!value) return "<null>";
    JSStringRef string = JSValueToStringCopy(ctx, value, nullptr);
    if (!string) return "<unconvertible>";
    std::string result(JSStringGetMaximumUTF8CStringSize(string), '\0');
    result.resize(JSStringGetUTF8CString(string, result.data(), result.size()) - 1);
    JSStringRelease(string);
    return result;
}

JSValueRef eval(JSContextRef ctx, const char *source, JSValueRef *exception = nullptr)
{
    JSStringRef script = JSStringCreateWithUTF8CString(source);
    JSValueRef local = nullptr;
    JSValueRef result = JSEvaluateScript(ctx, script, nullptr, nullptr, 1, exception ? exception : &local);
    JSStringRelease(script);
    if (!exception && local) line("  exception: %s", text(ctx, local).c_str());
    return result;
}

double number(JSContextRef ctx, const char *source)
{
    JSValueRef value = eval(ctx, source);
    return value ? JSValueToNumber(ctx, value, nullptr) : NAN;
}

void setFunction(JSContextRef ctx, const char *name, JSObjectCallAsFunctionCallback callback)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), jsName,
        JSObjectMakeFunctionWithCallback(ctx, jsName, callback), kJSPropertyAttributeNone, nullptr);
    JSStringRelease(jsName);
}

long nativeCalls;
JSValueRef nativeAdd(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef *exception)
{
    ++nativeCalls;
    if (argc != 2) {
        JSStringRef message = JSStringCreateWithUTF8CString("nativeAdd wants two arguments");
        JSValueRef error = JSValueMakeString(ctx, message);
        JSStringRelease(message);
        *exception = JSObjectMakeError(ctx, 1, &error, nullptr);
        return JSValueMakeUndefined(ctx);
    }
    return JSValueMakeNumber(ctx, JSValueToNumber(ctx, argv[0], nullptr) + JSValueToNumber(ctx, argv[1], nullptr));
}

long finalized, finalizedAtTeardown;
bool keptFinalized;
void finalize(JSObjectRef object)
{
    if (JSObjectGetPrivate(object) == reinterpret_cast<void *>(2)) ++finalized;
    if (JSObjectGetPrivate(object) == reinterpret_cast<void *>(3)) ++finalizedAtTeardown;
    if (JSObjectGetPrivate(object) == reinterpret_cast<void *>(1)) keptFinalized = true;
}

JSClassRef tokenClass;
JSValueRef makeToken(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef *)
{
    const auto batch = static_cast<uintptr_t>(argc ? JSValueToNumber(ctx, argv[0], nullptr) : 0);
    return JSObjectMake(ctx, tokenClass, reinterpret_cast<void *>(batch));
}

double milliseconds(auto start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
} // namespace

extern "C" int jsc_probe(FILE *report, const char *compileLog)
{
    out = report;
    line("JavaScriptCore from oven-sh/WebKit a0970ba0 (Bun's pinned prebuilt)");
    line("variant: %s", PROBE_JIT ? "JIT allowed" : "JSC_useJIT=false");
    // bmalloc's system-heap mode: Bun's allocator would give JSC an arena in
    // its reserved Structure range; the CRT-heap shim cannot, so JSC manages
    // that range itself. WebKit reads this before its first allocation.
    _putenv("Malloc=1");
    // JSC reads JSC_<option> from the environment once, on first context.
    WTF::setDataFile(compileLog);
    _putenv("JSC_reportBaselineCompileTimes=true");
    _putenv("JSC_reportDFGCompileTimes=true");
    _putenv("JSC_reportFTLCompileTimes=true");
    if (!PROBE_JIT) _putenv("JSC_useJIT=false");

    line("-- context");
    JSGlobalContextRef ctx = JSGlobalContextCreate(nullptr);
    check(ctx != nullptr, "JSGlobalContextCreate");
    if (!ctx) return line("COMPLETE: %d failed checks", ++failures), failures;

    line("-- evaluation");
    check(number(ctx, "1 + 2 * 3") == 7, "1 + 2 * 3 == 7");
    const std::string json = text(ctx, eval(ctx,
        "JSON.stringify({a: [1, 'two', {b: null}], c: 'é✓'.length, d: [3, 1, 2].sort()})"));
    check(json == "{\"a\":[1,\"two\",{\"b\":null}],\"c\":2,\"d\":[1,2,3]}", "JSON/array/string: " + json);
    const std::string date = text(ctx, eval(ctx, "new Date(Date.UTC(2026, 11, 14)).toISOString()"));
    check(date == "2026-12-14T00:00:00.000Z", "Date.UTC/toISOString: " + date);
    const std::string intl = text(ctx, eval(ctx,
        "[(1234567.891).toLocaleString('en-US'), (1234.5).toLocaleString('de-DE'),"
        " new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', dateStyle: 'long'}).format(0),"
        " new Intl.DisplayNames(['lv'], {type: 'region'}).of('DE')].join(' | ')"));
    check(intl == "1,234,567.891 | 1.234,5 | January 1, 1970 | V\xc4\x81" "cija", "ICU Intl (compressed data): " + intl);
    const std::string regex = text(ctx, eval(ctx, "'a1b22c333'.replace(/\\d+/g, m => m.length)"));
    check(regex == "a1b2c3", "RegExp with callback: " + regex);
    JSValueRef exception = nullptr;
    JSValueRef thrown = eval(ctx, "throw new TypeError('probe ' + 42)", &exception);
    check(!thrown && text(ctx, exception) == "TypeError: probe 42", "thrown exception: " + text(ctx, exception));
    exception = nullptr;
    eval(ctx, "function (", &exception);
    check(exception && text(ctx, exception).rfind("SyntaxError", 0) == 0, "syntax error: " + text(ctx, exception));
    const double promise = number(ctx,
        "var settled = 0; Promise.resolve(20).then(v => { settled = v + 1 }); settled");
    check(promise == 0 && number(ctx, "settled") == 21, "promise job ran after evaluation");

    line("-- native callback");
    setFunction(ctx, "nativeAdd", nativeAdd);
    const double sum = number(ctx, "var s = 0; for (var i = 0; i < 100000; ++i) s = nativeAdd(s, i); s");
    check(sum == 4999950000.0 && nativeCalls == 100000,
        "100000 calls, sum " + std::to_string((long long)sum) + ", calls " + std::to_string(nativeCalls));
    const std::string caught = text(ctx, eval(ctx, "try { nativeAdd(1) } catch (e) { e.message }"));
    check(caught == "nativeAdd wants two arguments", "native exception caught in JS: " + caught);

    line("-- garbage collection");
    JSClassDefinition definition = kJSClassDefinitionEmpty;
    definition.className = "Token";
    definition.finalize = finalize;
    tokenClass = JSClassCreate(&definition);
    setFunction(ctx, "makeToken", makeToken);
    JSObjectRef kept = JSObjectMake(ctx, tokenClass, reinterpret_cast<void *>(1));
    JSValueProtect(ctx, kept);
    eval(ctx, "(function () { for (var i = 0; i < 20000; ++i) makeToken(2); })()");
    eval(ctx, "var live = []; for (var i = 0; i < 50000; ++i) live.push({i: i, s: 'x' + i})");
    JSGarbageCollect(ctx);
    // Collections run as the heap grows: 3 million short-lived objects, with
    // a 10,000-element array of each 100,000th, give the collector work.
    const double churn = number(ctx,
        "var t = 0; for (var i = 0; i < 3000000; ++i) { var o = {a: i, b: [i]}; t += o.b[0] & 1;"
        " if (i % 100000 == 0) o.c = new Array(10000).fill(i) } t");
    // JSC sweeps dead cells lazily, when their blocks are reused: a second
    // batch of the same class reuses the first batch's blocks and finalizes it.
    eval(ctx, "(function () { for (var i = 0; i < 20000; ++i) makeToken(3); })()");
    const double survivors = number(ctx, "live.reduce((a, o) => a + o.i, 0)");
    check(churn == 1500000, "3 million short-lived allocations");
    check(finalized >= 10000 && !keptFinalized,
        "collector finalized " + std::to_string(finalized) + " of 20000 dropped objects; protected object kept");
    check(JSObjectGetPrivate(kept) == reinterpret_cast<void *>(1), "protected object still usable");
    check(survivors == 1249975000.0 && number(ctx, "live[49999].s === 'x49999' ? 1 : 0") == 1,
        "50000 reachable objects intact after collections");

    line("-- JIT evidence");
    auto &allocator = JSC::ExecutableAllocator::singleton();
    const size_t before = JSC::ExecutableAllocator::allocatedByteCount();
    line("executable allocator valid: %s; allocated before hot code: %zu bytes, committed %zu",
        allocator.isValid() ? "yes" : "no", before, JSC::ExecutableAllocator::committedByteCount());
    eval(ctx, "function hot(n) { var x = 0; for (var i = 0; i < n; ++i) x = (x + i * 7) % 1000003; return x }");
    const char *expected[] = {"hot(1000)", "hot(30000000)"};
    double times[2];
    for (int round = 0; round < 2; ++round) {
        // Independently computed: the same recurrence in C.
        long long n = round ? 30000000 : 1000, x = 0;
        for (long long i = 0; i < n; ++i) x = (x + i * 7) % 1000003;
        const auto start = std::chrono::steady_clock::now();
        const double value = number(ctx, expected[round]);
        times[round] = milliseconds(start);
        check(value == double(x), std::string(expected[round]) + " = " + std::to_string((long long)value));
    }
    const size_t after = JSC::ExecutableAllocator::allocatedByteCount();
    line("allocated after hot code: %zu bytes, committed %zu; hot(30000000) took %.1f ms",
        after, JSC::ExecutableAllocator::committedByteCount(), times[1]);
    if (PROBE_JIT)
        check(allocator.isValid() && after > before, "JIT emitted code into executable memory");
    else
        line("INFO no-JIT control: allocator %s, %zu bytes", allocator.isValid() ? "valid" : "invalid", after);

    line("-- teardown");
    JSValueUnprotect(ctx, kept);
    {
        JSC::JSLockHolder lock{reinterpret_cast<JSC::JSGlobalObject *>(ctx)};
        JSGlobalContextRelease(ctx);
    }
    JSClassRelease(tokenClass);
    // Destroying the VM finalizes every object that is still allocated.
    check(keptFinalized && finalizedAtTeardown == 20000,
        "context released; VM destruction finalized " + std::to_string(finalizedAtTeardown)
            + " of 20000 remaining objects and the formerly protected one");
    line("COMPLETE: %d failed checks", failures);
    return failures;
}
