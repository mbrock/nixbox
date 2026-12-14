// A consumer of library.nix that knows only javascriptcore.pc and
// nixbox-jsc.h. It checks what the embedder's pieces provide (allocator,
// ICU hook, teardown under the lock) and runs the shared T3 workload.
//   jsc-library-check "JSC OPTIONS" WORKLOAD.js
#include <nixbox-jsc.h>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

namespace {
JSGlobalContextRef ctx;
int failures;

void check(bool ok, const std::string &what)
{
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    std::fflush(stdout);
}

std::string text(JSValueRef value)
{
    JSStringRef string = value ? JSValueToStringCopy(ctx, value, nullptr) : nullptr;
    if (!string) return "<none>";
    std::string result(JSStringGetMaximumUTF8CStringSize(string), '\0');
    result.resize(JSStringGetUTF8CString(string, result.data(), result.size()) - 1);
    JSStringRelease(string);
    return result;
}

JSValueRef eval(const std::string &source)
{
    JSStringRef script = JSStringCreateWithUTF8CString(source.c_str());
    JSValueRef exception = nullptr;
    JSValueRef result = JSEvaluateScript(ctx, script, nullptr, nullptr, 1, &exception);
    JSStringRelease(script);
    if (exception) std::printf("  exception: %s\n", text(exception).c_str());
    return exception ? nullptr : result;
}

double number(const std::string &source)
{
    JSValueRef value = eval(source);
    return value ? JSValueToNumber(ctx, value, nullptr) : NAN;
}

long finalized;
void finalize(JSObjectRef) { ++finalized; }
} // namespace

int main(int argc, char **argv)
{
    const char *options = argc > 1 ? argv[1] : "";
    std::printf("javascriptcore library check, options \"%s\"\n", options);
    nixbox_jsc_initialize(options);
    ctx = JSGlobalContextCreate(nullptr);
    check(ctx != nullptr, "JSGlobalContextCreate");
    if (!ctx) return 1;

    check(text(eval("JSON.stringify({a: [1, 'two'], b: 'é✓'.length})")) == "{\"a\":[1,\"two\"],\"b\":2}", "JSON and strings");
    const std::string intl = text(eval(
        "[(1234567.891).toLocaleString('en-US'), (1234.5).toLocaleString('de-DE'),"
        " new Intl.DisplayNames(['lv'], {type: 'region'}).of('DE')].join(' | ')"));
    check(intl == "1,234,567.891 | 1.234,5 | V\xc4\x81" "cija", "Intl through the ICU hook: " + intl);
    check(number("var s = 0; Promise.resolve(41).then(v => { s = v + 1 }); s") == 0 && number("s") == 42,
          "promise job after evaluation");

    // Every object of this class must be finalized when the VM is destroyed.
    JSClassDefinition definition = kJSClassDefinitionEmpty;
    definition.className = "Token";
    definition.finalize = finalize;
    JSClassRef tokenClass = JSClassCreate(&definition);
    JSObjectRef tokens = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
    JSStringRef tokensName = JSStringCreateWithUTF8CString("tokens");
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), tokensName, tokens, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(tokensName);
    for (unsigned i = 0; i < 1000; ++i)
        JSObjectSetPropertyAtIndex(ctx, tokens, i, JSObjectMake(ctx, tokenClass, nullptr), nullptr);
    check(number("var t = 0; for (var i = 0; i < 2000000; ++i) { var o = {a: i, b: [i]}; t += o.b[0] & 1 } t") == 1000000,
          "2 million short-lived allocations");

    if (argc > 2) {
        std::ifstream file{argv[2], std::ios::binary};
        const std::string workload{std::istreambuf_iterator<char>{file}, {}};
        check(!workload.empty() && eval(workload) != nullptr, std::string{"evaluate "} + argv[2]);
        // The order and folds of probes/t3-bench/workload/README.md.
        const double ok = number(R"(
            (function () {
              var fold = function (h, v) { return Math.imul(h ^ v, 16777619) >>> 0 };
              var e = benchInfo.expected, init = benchInit(), s = 2166136261, u = 2166136261;
              for (var i = 0; i < benchInfo.switches; ++i) s = fold(s, benchSwitch(i));
              for (var i = 0; i < benchInfo.updates; ++i) u = fold(u, benchUpdate(i));
              return init === e.init && s === e.switches && u === e.updates ? 1 : 0;
            })())");
        check(ok == 1, "T3 workload checksums match benchInfo.expected");
    }

    nixbox_jsc_release_context(ctx);
    JSClassRelease(tokenClass);
    check(finalized == 1000, "VM destroyed under the lock, finalized " + std::to_string(finalized) + " of 1000");
    std::printf("COMPLETE: %d failed checks\n", failures);
    return failures ? 1 : 0;
}
