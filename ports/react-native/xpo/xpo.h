// Xpo hardware modules for react-native-xbox-360 apps on Xbox UWP: native
// implementations of the `__xpo` functions that upstream's xpo-storage,
// xpo-haptics, xpo-audio, xpo-device and xpo-display packages call.
#pragma once

typedef struct JSContext JSContext;
typedef struct SDL_Gamepad SDL_Gamepad;

#ifdef __cplusplus
extern "C" {
#endif

// Adds the functions to globalThis.__xpo. Call once, after creating the
// runtime and before evaluating the bundle: xpo-device and xpo-storage read
// constants while their modules load.
void rnx_xpo_install(JSContext *context);

// Call once per frame on the JS thread, after handling SDL events and before
// js_runtime_tick, with the gamepad in use (NULL when none). Applies rumble
// requested since the last frame and settles finished tones.
void rnx_xpo_tick(SDL_Gamepad *gamepad);

#ifdef __cplusplus
}
#endif
