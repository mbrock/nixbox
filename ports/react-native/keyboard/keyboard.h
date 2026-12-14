// Text entry for upstream's TextInput on Xbox UWP, replacing
// native/ui/keyboard-host.c. keyboard.c implements upstream's keyboard API
// (keyboard_open, keyboard_frame, keyboard_is_open, ui_show_keyboard);
// keyboard-uwp.cpp adds the console's on-screen keyboard.
#pragma once

#include <SDL3/SDL_events.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Give every SDL event to this first; it returns true for events it used.
// Typing on a physical keyboard edits the focused TextInput. While a field
// is being edited, Backspace deletes, Enter submits (Shift+Enter adds a line
// in a multiline field), and Escape stops editing.
bool keyboard_event(const SDL_Event *event);

// True while the on-screen keyboard is up. The host should then pass an
// empty UiGamepad to ui_frame: the keyboard is driven with the controller,
// and the same presses must not move focus underneath it.
bool keyboard_captures_gamepad(void);

#ifdef __cplusplus
}
#endif
