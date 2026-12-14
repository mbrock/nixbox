// Only the C binding surface used by upstream's UI and timers, Xpo and
// WinHTTP. The JSC build selects this header instead of linking QuickJS.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct JSContext JSContext;
typedef const struct OpaqueJSValue *JSValue;
typedef JSValue JSValueConst;
typedef JSValue JSCFunction(JSContext *, JSValue, int, JSValue *);
typedef JSValue JSCFunctionMagic(JSContext *, JSValue, int, JSValue *, int);
typedef struct JSCFunctionListEntry {
  const char *name;
  int length;
  JSCFunction *call;
  JSCFunctionMagic *callMagic;
  int magic;
  const struct JSCFunctionListEntry *members;
  int flags;
} JSCFunctionListEntry;

#define JS_CFUNC_DEF(name, n, fn) {name, n, fn, NULL, 0, NULL, JS_PROP_C_W_E}
#define JS_CFUNC_MAGIC_DEF(name, n, fn, magic) {name, n, NULL, fn, magic, NULL, JS_PROP_C_W_E}
#define JS_OBJECT_DEF(name, list, n, flags) {name, n, NULL, NULL, 0, list, flags}
enum { JS_PROP_CONFIGURABLE = 1, JS_PROP_WRITABLE = 2, JS_PROP_ENUMERABLE = 4, JS_PROP_C_W_E = 7 };

JSContext *jsc_create(void *runtime);
void JS_FreeContext(JSContext *);
void *JS_GetContextOpaque(JSContext *);
JSValue jsc_eval(JSContext *, const char *, size_t, const char *);
JSValue JS_DupValue(JSContext *, JSValue);
void JS_FreeValue(JSContext *, JSValue);
JSValue JS_GetException(JSContext *);
JSValue JS_ThrowTypeError(JSContext *, const char *, ...);
#define JS_EXCEPTION NULL
#define JS_IsException(value) ((value) == JS_EXCEPTION)

// The bindings always name their context parameter `context`.
#define JS_UNDEFINED JS_NewUndefined(context)
#define JS_NULL jsc_null(context)
#define JS_TRUE JS_NewBool(context, true)
#define JS_FALSE JS_NewBool(context, false)
#define JS_IsNumber(v) jsc_is_number(context, v)
#define JS_IsString(v) jsc_is_string(context, v)
#define JS_IsObject(v) jsc_is_object(context, v)
JSValue JS_NewUndefined(JSContext *);
JSValue jsc_null(JSContext *);
bool jsc_is_number(JSContext *, JSValue);
bool jsc_is_string(JSContext *, JSValue);
bool jsc_is_object(JSContext *, JSValue);
bool JS_IsFunction(JSContext *, JSValue);
JSValue JS_NewBool(JSContext *, bool);
JSValue JS_NewFloat64(JSContext *, double);
#define JS_NewInt32 JS_NewFloat64
#define JS_NewUint32 JS_NewFloat64
bool JS_ToBool(JSContext *, JSValue);
int JS_ToInt32(JSContext *, int32_t *, JSValue);
int JS_ToUint32(JSContext *, uint32_t *, JSValue);
int JS_ToFloat64(JSContext *, double *, JSValue);
JSValue JS_NewString(JSContext *, const char *);
JSValue JS_NewStringLen(JSContext *, const char *, size_t);
const char *JS_ToCStringLen(JSContext *, size_t *, JSValue);
#define JS_ToCString(c, v) JS_ToCStringLen(c, NULL, v)
void JS_FreeCString(JSContext *, const char *);
JSValue JS_NewArrayBufferCopy(JSContext *, const uint8_t *, size_t);
uint8_t *JS_GetArrayBuffer(JSContext *, size_t *, JSValue);

JSValue JS_GetGlobalObject(JSContext *);
JSValue JS_NewObject(JSContext *);
JSValue JS_NewArray(JSContext *);
JSValue JS_NewError(JSContext *);
JSValue JS_NewPromiseCapability(JSContext *, JSValue *);
JSValue JS_GetPropertyStr(JSContext *, JSValue, const char *);
JSValue JS_GetPropertyUint32(JSContext *, JSValue, uint32_t);
void JS_DefinePropertyValueStr(JSContext *, JSValue, const char *, JSValue, int);
#define JS_SetPropertyStr(c, obj, key, v) JS_DefinePropertyValueStr(c, obj, key, v, JS_PROP_C_W_E)
void JS_SetPropertyUint32(JSContext *, JSValue, uint32_t, JSValue);
void JS_SetPropertyFunctionList(JSContext *, JSValue, const JSCFunctionListEntry *, int);
JSValue JS_NewCFunction(JSContext *, JSCFunction *, const char *, int);
JSValue JS_Call(JSContext *, JSValue, JSValue, int, JSValue *);

#ifdef __cplusplus
}
#endif
