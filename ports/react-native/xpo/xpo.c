#include "xpo.h"

#include "js-runtime.h"
#include "xpo-internal.h"

static JSContext *installedContext;

JSValue xpo_promise_create(JSContext *context, XpoPromise *promise) {
  JSValue functions[2];
  JSValue value = JS_NewPromiseCapability(context, functions);
  promise->resolve = functions[0];
  promise->reject = functions[1];
  return value;
}

static void promise_settle(JSContext *context, XpoPromise *promise, JSValueConst settle, JSValue value) {
  JS_FreeValue(context, JS_Call(context, settle, JS_UNDEFINED, 1, &value));
  JS_FreeValue(context, value);
  JS_FreeValue(context, promise->resolve);
  JS_FreeValue(context, promise->reject);
  promise->resolve = JS_UNDEFINED;
  promise->reject = JS_UNDEFINED;
}

void xpo_promise_resolve(JSContext *context, XpoPromise *promise, JSValue value) {
  promise_settle(context, promise, promise->resolve, value);
}

// Rejects with an Error carrying `code`, as upstream's modules do.
void xpo_promise_reject(JSContext *context, XpoPromise *promise, const char *code, const char *message) {
  JSValue error = JS_NewError(context);
  JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
  promise_settle(context, promise, promise->reject, error);
}

void xpo_register(JSContext *context, const char *name, JSCFunction *function, int argumentCount) {
  js_runtime_register_function(js_runtime_from_context(context), "__xpo", name, function, argumentCount);
}

void rnx_xpo_install(JSContext *context) {
  installedContext = context;
  xpo_platform_start();
  xpo_storage_install(context);
  xpo_haptics_install(context);
  xpo_audio_install(context);
  xpo_device_install(context);
}

void rnx_xpo_tick(SDL_Gamepad *gamepad) {
  xpo_haptics_tick(gamepad);
  if (installedContext) xpo_audio_tick(installedContext);
}
