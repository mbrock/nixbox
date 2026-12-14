#define JS_NO_EXPORT 1
#include <JavaScriptCore/JavaScript.h>
#include "quickjs.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Exported by both WebKitGTK and Bun's WebKit, but only in the private SDK.
extern "C" void JSGlobalContextSetUnhandledRejectionCallback(JSGlobalContextRef, JSObjectRef, JSValueRef *);

#ifdef _WIN32
#include <nixbox-jsc.h>
#endif

struct JSContext {
  JSGlobalContextRef vm;
  void *runtime;
  JSValue exception = nullptr;
  std::unordered_map<JSObjectRef, JSCFunctionListEntry> bindings;
};

namespace {
struct String {
  JSStringRef ref;
  explicit String(const char *text) : ref(JSStringCreateWithUTF8CString(text)) {}
  ~String() { if (ref) JSStringRelease(ref); }
  operator JSStringRef() const { return ref; }
};

JSObjectRef object(JSValue v) { return const_cast<JSObjectRef>(v); }

// New and fetched values are owned. Arguments are borrowed. Property setters
// and the native callback trampoline consume a reference, as QuickJS does.
JSValue result(JSContext *c, JSValue value, JSValue error) {
  if (!error) return JS_DupValue(c, value);
  JS_FreeValue(c, c->exception);
  c->exception = JS_DupValue(c, error);
  return JS_EXCEPTION;
}

JSValue invoke(JSContextRef vm, JSObjectRef fn, JSObjectRef self, size_t count,
               const JSValue args[], JSValue *error) {
  auto *c = static_cast<JSContext *>(JSObjectGetPrivate(JSContextGetGlobalObject(vm)));
  const auto &binding = c->bindings.at(fn);
  // Upstream handlers read up to the declared arity even on a short call.
  std::vector<JSValue> padded;
  auto *argv = const_cast<JSValue *>(args);
  if (count < static_cast<size_t>(binding.length)) {
    padded.resize(binding.length, JSValueMakeUndefined(vm));
    if (count) std::memcpy(padded.data(), args, count * sizeof(JSValue));
    argv = padded.data();
  }
  JSValue value = binding.call ? binding.call(c, self, count, argv)
                               : binding.callMagic(c, self, count, argv, binding.magic);
  if (c->exception) {
    *error = JS_GetException(c);
    JS_FreeValue(c, *error);
  }
  JS_FreeValue(c, value);
  return value;
}

JSValue bindFunction(JSContext *c, const JSCFunctionListEntry &entry) {
  JSObjectRef fn = JSObjectMakeFunctionWithCallback(c->vm, String(entry.name), invoke);
  c->bindings.emplace(fn, entry);
  JSValueProtect(c->vm, fn);  // The binding table lives as long as the VM.
  return JS_DupValue(c, fn);
}

JSValue rejection(JSContextRef vm, JSObjectRef, JSObjectRef, size_t count, const JSValue args[], JSValue *) {
  auto *c = static_cast<JSContext *>(JSObjectGetPrivate(JSContextGetGlobalObject(vm)));
  if (count >= 2) {
    const char *message = JS_ToCString(c, args[1]);
    std::printf("Unhandled promise rejection: %s\n", message ? message : "unknown");
    JS_FreeCString(c, message);
  }
  return JSValueMakeUndefined(vm);
}
}

JSContext *jsc_create(void *runtime) {
#ifdef _WIN32
  nixbox_jsc_initialize(nullptr);
#endif
  JSClassDefinition def = kJSClassDefinitionEmpty;
  JSClassRef global = JSClassCreate(&def);
  auto *c = new JSContext{JSGlobalContextCreate(global), runtime};
  JSClassRelease(global);
  JSObjectSetPrivate(JSContextGetGlobalObject(c->vm), c);
  JSGlobalContextSetUnhandledRejectionCallback(c->vm, JSObjectMakeFunctionWithCallback(c->vm, nullptr, rejection), nullptr);
  // A Promise reaction shares the engine's FIFO with await and .then().
  String bootstrap(R"JS(
    globalThis.queueMicrotask = function queueMicrotask(callback) {
      if (typeof callback !== 'function') throw new TypeError('callback is not a function');
      Promise.resolve().then(() => { callback(); });
    };
  )JS");
  JSEvaluateScript(c->vm, bootstrap, nullptr, nullptr, 1, nullptr);
  return c;
}

void JS_FreeContext(JSContext *c) {
  for (auto &binding : c->bindings) JSValueUnprotect(c->vm, binding.first);
  JS_FreeValue(c, c->exception);
#ifdef _WIN32
  nixbox_jsc_release_context(c->vm);
#else
  JSGlobalContextRelease(c->vm);
#endif
  delete c;
}

void *JS_GetContextOpaque(JSContext *c) { return c->runtime; }

JSValue jsc_eval(JSContext *c, const char *source, size_t length, const char *file) {
  String script(std::string(source, length).c_str());
  if (!script.ref) return JS_ThrowTypeError(c, "Invalid UTF-8 in %s", file);
  JSValue error = nullptr;
  JSValue value = JSEvaluateScript(c->vm, script, nullptr, String(file), 1, &error);
  return result(c, value, error);
}

JSValue JS_DupValue(JSContext *c, JSValue v) {
  if (v) JSValueProtect(c->vm, v);
  return v;
}

void JS_FreeValue(JSContext *c, JSValue v) {
  if (v) JSValueUnprotect(c->vm, v);
}

JSValue JS_GetException(JSContext *c) { return std::exchange(c->exception, nullptr); }

JSValue JS_ThrowTypeError(JSContext *c, const char *format, ...) {
  char message[512];
  va_list args;
  va_start(args, format);
  std::vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  JSValue ctor = JSObjectGetProperty(c->vm, JSContextGetGlobalObject(c->vm), String("TypeError"), nullptr);
  JSValue text = JSValueMakeString(c->vm, String(message));
  JSValue error = JSObjectCallAsConstructor(c->vm, object(ctor), 1, &text, nullptr);
  return result(c, nullptr, error);
}

JSValue JS_NewUndefined(JSContext *c) { return JSValueMakeUndefined(c->vm); }
JSValue jsc_null(JSContext *c) { return JSValueMakeNull(c->vm); }
bool jsc_is_number(JSContext *c, JSValue v) { return v && JSValueIsNumber(c->vm, v); }
bool jsc_is_string(JSContext *c, JSValue v) { return v && JSValueIsString(c->vm, v); }
bool jsc_is_object(JSContext *c, JSValue v) { return v && JSValueIsObject(c->vm, v); }
bool JS_IsFunction(JSContext *c, JSValue v) { return jsc_is_object(c, v) && JSObjectIsFunction(c->vm, object(v)); }
JSValue JS_NewBool(JSContext *c, bool b) { return JSValueMakeBoolean(c->vm, b); }
JSValue JS_NewFloat64(JSContext *c, double n) { return JSValueMakeNumber(c->vm, n); }
bool JS_ToBool(JSContext *c, JSValue v) { return v && JSValueToBoolean(c->vm, v); }

template<typename T, typename Convert>
static int convert(JSContext *c, T *out, JSValue v, Convert fn) {
  if (!v) return -1;
  JSValue error = nullptr;
  *out = fn(c->vm, v, &error);
  if (!error) return 0;
  result(c, nullptr, error);
  return -1;
}
int JS_ToInt32(JSContext *c, int32_t *out, JSValue v) { return convert(c, out, v, JSValueToInt32); }
int JS_ToUint32(JSContext *c, uint32_t *out, JSValue v) { return convert(c, out, v, JSValueToUInt32); }
int JS_ToFloat64(JSContext *c, double *out, JSValue v) { return convert(c, out, v, JSValueToNumber); }

JSValue JS_NewString(JSContext *c, const char *text) {
  String str(text);
  if (!str.ref) return JS_ThrowTypeError(c, "Invalid UTF-8");
  return JS_DupValue(c, JSValueMakeString(c->vm, str));
}

JSValue JS_NewStringLen(JSContext *c, const char *text, size_t length) {
  // Network bodies need not be terminated and may contain embedded NULs.
  std::string bytes(text, length);
  if (bytes.find('\0') == std::string::npos) return JS_NewString(c, bytes.c_str());
  std::vector<JSChar> chars;
  for (size_t i = 0; i < length;) {
    if (!bytes[i]) { chars.push_back(0); ++i; continue; }
    String part(bytes.c_str() + i);
    if (!part.ref) return JS_ThrowTypeError(c, "Invalid UTF-8");
    auto *start = JSStringGetCharactersPtr(part);
    chars.insert(chars.end(), start, start + JSStringGetLength(part));
    i += std::strlen(bytes.c_str() + i);
  }
  JSStringRef str = JSStringCreateWithCharacters(chars.data(), chars.size());
  JSValue v = JSValueMakeString(c->vm, str);
  JSStringRelease(str);
  return JS_DupValue(c, v);
}

const char *JS_ToCStringLen(JSContext *c, size_t *length, JSValue v) {
  if (!v) return nullptr;
  JSValue error = nullptr;
  JSStringRef str = JSValueToStringCopy(c->vm, v, &error);
  if (!str) { result(c, nullptr, error); return nullptr; }
  size_t size = JSStringGetMaximumUTF8CStringSize(str);
  auto *text = static_cast<char *>(std::malloc(size));
  size_t written = JSStringGetUTF8CString(str, text, size);
  JSStringRelease(str);
  if (length) *length = written - 1;
  return text;
}

void JS_FreeCString(JSContext *, const char *text) { std::free(const_cast<char *>(text)); }

JSValue JS_NewArrayBufferCopy(JSContext *c, const uint8_t *bytes, size_t length) {
  void *buffer = std::malloc(length ? length : 1);
  if (length) std::memcpy(buffer, bytes, length);
  JSValue error = nullptr;
  JSObjectRef array = JSObjectMakeArrayBufferWithBytesNoCopy(c->vm, buffer, length,
    [](void *ptr, void *) { std::free(ptr); }, nullptr, &error);
  return result(c, array, error);
}

uint8_t *JS_GetArrayBuffer(JSContext *c, size_t *length, JSValue v) {
  if (!v || JSValueGetTypedArrayType(c->vm, v, nullptr) != kJSTypedArrayTypeArrayBuffer) {
    JS_ThrowTypeError(c, "Expected an ArrayBuffer");
    return nullptr;
  }
  *length = JSObjectGetArrayBufferByteLength(c->vm, object(v), nullptr);
  static uint8_t empty;
  if (!*length) return &empty;
  return static_cast<uint8_t *>(JSObjectGetArrayBufferBytesPtr(c->vm, object(v), nullptr));
}

JSValue JS_GetGlobalObject(JSContext *c) { return JS_DupValue(c, JSContextGetGlobalObject(c->vm)); }
JSValue JS_NewObject(JSContext *c) { return JS_DupValue(c, JSObjectMake(c->vm, nullptr, nullptr)); }
JSValue JS_NewArray(JSContext *c) { return JS_DupValue(c, JSObjectMakeArray(c->vm, 0, nullptr, nullptr)); }
JSValue JS_NewError(JSContext *c) { return JS_DupValue(c, JSObjectMakeError(c->vm, 0, nullptr, nullptr)); }

JSValue JS_NewPromiseCapability(JSContext *c, JSValue *functions) {
  JSObjectRef resolve, reject;
  JSObjectRef promise = JSObjectMakeDeferredPromise(c->vm, &resolve, &reject, nullptr);
  functions[0] = JS_DupValue(c, resolve);
  functions[1] = JS_DupValue(c, reject);
  return JS_DupValue(c, promise);
}

JSValue JS_GetPropertyStr(JSContext *c, JSValue obj, const char *key) {
  if (!jsc_is_object(c, obj)) return JS_NewUndefined(c);
  JSValue error = nullptr;
  JSValue v = JSObjectGetProperty(c->vm, object(obj), String(key), &error);
  return result(c, v, error);
}

JSValue JS_GetPropertyUint32(JSContext *c, JSValue obj, uint32_t index) {
  if (!jsc_is_object(c, obj)) return JS_NewUndefined(c);
  JSValue error = nullptr;
  JSValue v = JSObjectGetPropertyAtIndex(c->vm, object(obj), index, &error);
  return result(c, v, error);
}

void JS_DefinePropertyValueStr(JSContext *c, JSValue obj, const char *key, JSValue v, int flags) {
  JSPropertyAttributes attrs = kJSPropertyAttributeNone;
  if (!(flags & JS_PROP_ENUMERABLE)) attrs |= kJSPropertyAttributeDontEnum;
  if (!(flags & JS_PROP_CONFIGURABLE)) attrs |= kJSPropertyAttributeDontDelete;
  if (!(flags & JS_PROP_WRITABLE)) attrs |= kJSPropertyAttributeReadOnly;
  if (v) JSObjectSetProperty(c->vm, object(obj), String(key), v, attrs, nullptr);
  JS_FreeValue(c, v);
}

void JS_SetPropertyUint32(JSContext *c, JSValue obj, uint32_t index, JSValue v) {
  JSObjectSetPropertyAtIndex(c->vm, object(obj), index, v, nullptr);
  JS_FreeValue(c, v);
}

void JS_SetPropertyFunctionList(JSContext *c, JSValue obj, const JSCFunctionListEntry *list, int length) {
  for (int i = 0; i < length; ++i) {
    const auto &entry = list[i];
    JSValue value = entry.members ? JS_NewObject(c) : bindFunction(c, entry);
    if (entry.members) JS_SetPropertyFunctionList(c, value, entry.members, entry.length);
    JS_DefinePropertyValueStr(c, obj, entry.name, value, entry.flags);
  }
}

JSValue JS_NewCFunction(JSContext *c, JSCFunction *fn, const char *name, int length) {
  return bindFunction(c, JS_CFUNC_DEF(name, length, fn));
}

JSValue JS_Call(JSContext *c, JSValue fn, JSValue self, int count, JSValue *args) {
  JSValue error = nullptr;
  JSValue v = JSObjectCallAsFunction(c->vm, object(fn), jsc_is_object(c, self) ? object(self) : nullptr,
                                     count, args, &error);
  return result(c, v, error);
}
