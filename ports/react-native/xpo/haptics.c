// xpo-haptics' native half (vibrate, vibrateUser, controllerInfo) on SDL's
// gamepad rumble. JS only records the request; rnx_xpo_tick applies it to
// the gamepad the host passes in that frame, so no gamepad pointer outlives
// the host's own handling of SDL_EVENT_GAMEPAD_REMOVED. SDL ends the rumble
// after its duration; vibrate(0, 0, 0) stops it.
#include <SDL3/SDL.h>

#include "xpo-internal.h"

static struct {
  bool isPending;
  float left, right;
  uint32_t durationMs;
} request;
static bool hasGamepad;
static XpoRumbleResult lastResult;

XpoRumbleResult xpo_haptics_last_result(void) { return lastResult; }

static float unit(JSContext *context, JSValueConst value) {
  double result = 0;
  JS_ToFloat64(context, &result, value);
  return result < 0 ? 0 : result > 1 ? 1 : (float)result;
}

static void vibrate(JSContext *context, JSValueConst left, JSValueConst right, JSValueConst duration) {
  double durationMs = 0;
  JS_ToFloat64(context, &durationMs, duration);
  request.left = unit(context, left);
  request.right = unit(context, right);
  request.durationMs = durationMs > 0 ? (uint32_t)SDL_min(durationMs, 60000.0) : 0;
  request.isPending = true;
}

static JSValue js_vibrate(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  vibrate(context, argv[0], argv[1], argv[2]);
  return JS_UNDEFINED;
}

// Only the host's one gamepad, which upstream calls user 0, can rumble.
static JSValue js_vibrate_user(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t user = -1;
  JS_ToInt32(context, &user, argv[0]);
  if (user == 0) vibrate(context, argv[1], argv[2], argv[3]);
  return JS_UNDEFINED;
}

static JSValue js_controller_info(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t user = -1;
  JS_ToInt32(context, &user, argv[0]);
  if (user != 0 || !hasGamepad) return JS_NULL;
  // XInput's values for a wired or wireless standard gamepad.
  JSValue info = JS_NewObject(context);
  JS_SetPropertyStr(context, info, "type", JS_NewUint32(context, 1));
  JS_SetPropertyStr(context, info, "subType", JS_NewUint32(context, 1));
  JS_SetPropertyStr(context, info, "flags", JS_NewUint32(context, 0));
  JS_SetPropertyStr(context, info, "batteryLevel", JS_NULL);
  JS_SetPropertyStr(context, info, "batteryType", JS_NULL);
  JS_SetPropertyStr(context, info, "signalStrength", JS_NULL);
  return info;
}

void xpo_haptics_install(JSContext *context) {
  xpo_register(context, "vibrate", js_vibrate, 3);
  xpo_register(context, "vibrateUser", js_vibrate_user, 4);
  xpo_register(context, "controllerInfo", js_controller_info, 1);
}

void xpo_haptics_tick(SDL_Gamepad *gamepad) {
  hasGamepad = gamepad != NULL;
  if (!request.isPending) return;
  request.isPending = false;
  if (!gamepad) {
    lastResult = XPO_RUMBLE_NO_GAMEPAD;
    return;
  }
  bool ok = SDL_RumbleGamepad(gamepad, (Uint16)(request.left * 0xFFFF), (Uint16)(request.right * 0xFFFF), request.durationMs);
  if (!ok && lastResult != XPO_RUMBLE_FAILED) SDL_Log("xpo: rumble failed: %s", SDL_GetError());
  lastResult = ok ? XPO_RUMBLE_OK : XPO_RUMBLE_FAILED;
}
