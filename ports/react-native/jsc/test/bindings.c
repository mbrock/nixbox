// Exercise the parts of the bridge used by WinHTTP and Xpo without a device.
#include "js-runtime.h"
#include <string.h>

static JSValue settle[2];

static JSValue later(JSContext *context, JSValue self, int argc, JSValue *argv) {
  return JS_NewPromiseCapability(context, settle);
}

static JSValue echo(JSContext *context, JSValue self, int argc, JSValue *argv) {
  size_t length;
  if (JS_IsString(argv[0])) {
    const char *text = JS_ToCStringLen(context, &length, argv[0]);
    JSValue result = JS_NewStringLen(context, text, length);
    JS_FreeCString(context, text);
    return result;
  }
  uint8_t *data = JS_GetArrayBuffer(context, &length, argv[0]);
  return data ? JS_NewArrayBufferCopy(context, data, length) : JS_EXCEPTION;
}

#define EVAL(source) js_runtime_eval(runtime, source, sizeof(source) - 1, "bindings.js")

int main(void) {
  JsRuntime *runtime = js_runtime_create((JsRuntimeOptions){0});
  JSContext *context = js_runtime_context(runtime);
  js_runtime_register_function(runtime, "test", "echo", echo, 1);
  js_runtime_register_function(runtime, "test", "later", later, 0);
  if (!EVAL(
    "const str = 'a\\0🚀漢字'; if (test.echo(str) !== str) throw Error('utf8');"
    "const input = new Uint8Array([255,0,19]); const copy = new Uint8Array(test.echo(input.buffer));"
    "input[0] = 0; if (copy.join() !== '255,0,19') throw Error('buffer');"
    "try { test.echo(); throw Error('missing TypeError'); } catch(e) { if (!(e instanceof TypeError)) throw e; }"
    "let order = ''; test.later().then(x => order += x);"
    "Promise.resolve().then(() => order += 'p'); queueMicrotask(() => order += 'q');"
    "clearTimeout(setTimeout(() => order += 'x', 0));"
    "setImmediate(x => order += x, 'i'); requestAnimationFrame(() => order += 'f');"
    "for (let i = 0; i < 100000; i++) ({i, items: Array(20).fill(i)});")) return 1;
  JSValue arg = JS_NewString(context, "r");
  if (!js_runtime_call(runtime, settle[0], 1, &arg)) return 1;
  JS_FreeValue(context, arg);
  JS_FreeValue(context, settle[0]);
  JS_FreeValue(context, settle[1]);
  js_runtime_tick(runtime, js_runtime_now());
  if (!EVAL("if (order !== 'pqrif') throw Error(order);")) return 1;
  js_runtime_destroy(runtime);
  return 0;
}
