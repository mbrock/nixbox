// xpo-storage's native half: storageRoot, storageSharedRoot, storageRead,
// storageWrite, storageDelete, storageInfo. Files are small (AsyncStorage
// keeps one JSON file), so each call does its I/O at once and returns an
// already settled promise; the caller still sees it complete asynchronously.
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "xpo-internal.h"

static char root[1024];

// The app's own directory under LocalState. UWP gives a package no
// directory that other packages can write, so upstream's console-wide
// shared directory (used for screen margins) is the same one: each app keeps
// its own margins.
static void root_resolve(void) {
  if (root[0]) return;
  char *pref = SDL_GetPrefPath("nixbox", "react-native");
  if (!pref) return;
  SDL_snprintf(root, sizeof(root), "%sstorage\\", pref);
  SDL_free(pref);
  if (!xpo_directory_create(root)) SDL_Log("xpo: cannot create %s (Win32 error %u)", root, (unsigned)xpo_file_last_error());
}

static bool is_inside_root(const char *path) {
  size_t rootLength = strlen(root);
  return root[0] && path && SDL_strncasecmp(path, root, rootLength) == 0 && path[rootLength] &&
         !strstr(path, "..") && !strchr(path + rootLength, ':') && !strchr(path + rootLength, '/');
}

static const char *error_code(XpoFileStatus status) {
  switch (status) {
    case XPO_FILE_MISSING: return "ERR_FILE_NOT_FOUND";
    case XPO_FILE_DENIED: return "ERR_FILE_ACCESS_DENIED";
    case XPO_FILE_CORRUPT: return "ERR_FILE_UNREADABLE";
    case XPO_FILE_UNPROTECTED: return "ERR_STORAGE_PROTECTION";
    default: return "ERR_FILE_IO";
  }
}

static JSValue rejected(JSContext *context, const char *code, const char *message) {
  XpoPromise promise;
  JSValue result = xpo_promise_create(context, &promise);
  xpo_promise_reject(context, &promise, code, message);
  return result;
}

static JSValue settled(JSContext *context, const char *operation, XpoFileStatus status, JSValue value) {
  XpoPromise promise;
  JSValue result = xpo_promise_create(context, &promise);
  if (status == XPO_FILE_OK) {
    xpo_promise_resolve(context, &promise, value);
  } else {
    char message[128];
    SDL_snprintf(message, sizeof(message), "%s failed: %s (Win32 error %u)", operation, xpo_file_status_name(status), (unsigned)xpo_file_last_error());
    xpo_promise_reject(context, &promise, error_code(status), message);
    JS_FreeValue(context, value);
  }
  return result;
}

// Returns the path if it may be used, else NULL with *rejection set.
static const char *checked_path(JSContext *context, JSValueConst value, JSValue *rejection) {
  root_resolve();
  const char *path = JS_ToCString(context, value);
  if (is_inside_root(path)) return path;
  JS_FreeCString(context, path);
  *rejection = root[0] ? rejected(context, "ERR_FILE_OUTSIDE_ROOT", "The path is outside the app's storage directory")
                       : rejected(context, "ERR_STORAGE_UNAVAILABLE", "No storage directory");
  return NULL;
}

static JSValue js_root(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  root_resolve();
  return JS_NewString(context, root);
}

static JSValue js_read(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  JSValue rejection;
  const char *path = checked_path(context, argv[0], &rejection);
  if (!path) return rejection;
  char *data = NULL;
  size_t length = 0;
  XpoFileStatus status = xpo_file_read(path, &data, &length);
  JS_FreeCString(context, path);
  JSValue value = status == XPO_FILE_OK ? JS_NewStringLen(context, data, length) : JS_UNDEFINED;
  if (data) SDL_memset(data, 0, length);
  free(data);
  return settled(context, "read", status, value);
}

static JSValue js_write(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  JSValue rejection;
  const char *path = checked_path(context, argv[0], &rejection);
  if (!path) return rejection;
  size_t length = 0;
  const char *data = JS_ToCStringLen(context, &length, argv[1]);
  XpoFileStatus status = data ? xpo_file_write(path, data, length) : XPO_FILE_IO;
  JS_FreeCString(context, data);
  JS_FreeCString(context, path);
  return settled(context, "write", status, JS_NewFloat64(context, (double)length));
}

static JSValue js_delete(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  JSValue rejection;
  const char *path = checked_path(context, argv[0], &rejection);
  if (!path) return rejection;
  bool existed = false;
  XpoFileStatus status = xpo_file_delete(path, &existed);
  JS_FreeCString(context, path);
  return settled(context, "delete", status, JS_NewBool(context, existed));
}

static JSValue js_info(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  JSValue rejection;
  const char *path = checked_path(context, argv[0], &rejection);
  if (!path) return rejection;
  XpoFileInfo info;
  XpoFileStatus status = xpo_file_info(path, &info);
  JS_FreeCString(context, path);
  JSValue value = JS_NewObject(context);
  JS_SetPropertyStr(context, value, "exists", JS_NewBool(context, info.exists));
  JS_SetPropertyStr(context, value, "isDirectory", JS_NewBool(context, info.isDirectory));
  JS_SetPropertyStr(context, value, "size", JS_NewFloat64(context, info.size));
  JS_SetPropertyStr(context, value, "modificationTime", JS_NewFloat64(context, info.modificationTime));
  return settled(context, "info", status, value);
}

void xpo_storage_install(JSContext *context) {
  xpo_register(context, "storageRoot", js_root, 0);
  xpo_register(context, "storageSharedRoot", js_root, 0);
  xpo_register(context, "storageRead", js_read, 1);
  xpo_register(context, "storageWrite", js_write, 2);
  xpo_register(context, "storageDelete", js_delete, 1);
  xpo_register(context, "storageInfo", js_info, 1);
}
