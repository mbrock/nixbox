// Upstream's keyboard API for Xbox UWP. Upstream's Xbox 360 keyboard is a
// modal system dialog that reports the text once, when it closes. Here the
// field edits live instead: every change updates the view's value at once and
// sends onChangeText, and Enter sends onSubmitEditing. Text comes from the
// on-screen keyboard (keyboard-uwp.cpp) or from SDL's text input, which
// covers USB and Bluetooth keyboards and Device Portal's remote keyboard.
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "keyboard.h"
#include "ui-internal.h"

// keyboard-uwp.cpp. On other platforms there is no on-screen keyboard.
bool keyboard_system_show(const char *text, const char *title, bool multiline);
void keyboard_system_hide(void);
#ifndef SDL_PLATFORM_WINRT
bool keyboard_system_show(const char *text, const char *title, bool multiline) { return false; }
void keyboard_system_hide(void) {}
#endif

static bool isOpen;
static bool usesSystem;
static uint32_t targetTag;
static char *text;
static char *systemText;  // the on-screen keyboard's latest text, not applied yet
static enum { SYSTEM_OPEN, SYSTEM_CLOSED, SYSTEM_SUBMITTED } systemState;

static SDL_Window *text_window(void) {
  SDL_Window *window = SDL_GetKeyboardFocus();
  if (window) return window;
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  window = count ? windows[0] : NULL;
  SDL_free(windows);
  return window;
}

static bool is_text_input(const View *view) {
  return view && view->type == VIEW_TEXT_INPUT && view->isEditable;
}

static uint32_t codepoints(const char *utf8) {
  uint32_t count = 0;
  for (; *utf8; utf8++) count += ((unsigned char)*utf8 & 0xC0) != 0x80;
  return count;
}

static void publish(View *view) {
  ui_set_string(view->tag, PROP_VALUE, text);
  float none[] = {0};
  events_push(view, EVENT_CHANGE_TEXT, none, 0, text);
}

static void replace_text(const char *value) {
  free(text);
  text = strdup(value);
}

static void begin(View *view) {
  replace_text(view->value ? view->value : "");
  targetTag = view->tag;
  isOpen = true;
  usesSystem = false;
}

static void end(bool submit) {
  if (!isOpen) return;
  isOpen = false;
  View *view = view_lookup(targetTag);
  if (submit && view) {
    float none[] = {0};
    events_push(view, EVENT_SUBMIT_EDITING, none, 0, text);
  }
  if (usesSystem) keyboard_system_hide();
  usesSystem = false;
}

static void insert(View *view, const char *typed) {
  size_t length = strlen(text);
  size_t add = strlen(typed);
  if (view->maxLength) {
    // Keep whole characters that fit within maxLength.
    uint32_t room = view->maxLength > codepoints(text) ? view->maxLength - codepoints(text) : 0;
    size_t cut = 0;
    for (uint32_t count = 0; cut < add; cut++) {
      if (((unsigned char)typed[cut] & 0xC0) != 0x80 && count++ == room) break;
    }
    add = cut;
  }
  if (!add) return;
  text = realloc(text, length + add + 1);
  memcpy(text + length, typed, add);
  text[length + add] = 0;
  publish(view);
}

static void delete_last(View *view) {
  size_t length = strlen(text);
  if (!length) return;
  while (length > 0 && ((unsigned char)text[--length] & 0xC0) == 0x80) {}
  text[length] = 0;
  publish(view);
}

void keyboard_open(View *view, const char *title, const char *value) {
  if (isOpen && targetTag == view->tag && usesSystem) return;
  if (!isOpen || targetTag != view->tag) {
    end(false);
    begin(view);
  }
  // A physical-keyboard edit already under way keeps its text.
  free(systemText);
  systemText = NULL;
  usesSystem = keyboard_system_show(text, title, view->isMultiline);
  systemState = SYSTEM_OPEN;
}

void ui_show_keyboard(uint32_t tag, const char *title, const char *value) {
  View *view = view_lookup(tag);
  if (view) keyboard_open(view, title, value);
}

bool keyboard_is_open(void) {
  return isOpen;
}

bool keyboard_captures_gamepad(void) {
  return isOpen && usesSystem;
}

void keyboard_frame(void) {
  View *focused = ui.focused;
  if (isOpen) {
    View *view = view_lookup(targetTag);
    if (usesSystem && systemText && view && strcmp(systemText, text) != 0) {
      replace_text(systemText);
      publish(view);
    }
    if (!view) end(false);
    else if (usesSystem && systemState != SYSTEM_OPEN) end(systemState == SYSTEM_SUBMITTED);
    else if (focused != view) end(false);
  }
  // Keep SDL's text input on while a field has focus, so typing starts an
  // edit. Its own on-screen keyboard stays off: keyboard-uwp.cpp shows the
  // console's on A.
  SDL_Window *window = text_window();
  if (!window) return;
  bool wanted = isOpen || is_text_input(focused);
  if (wanted && !SDL_TextInputActive(window)) {
    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
    SDL_StartTextInput(window);
  } else if (!wanted && SDL_TextInputActive(window)) {
    SDL_StopTextInput(window);
  }
}

bool keyboard_event(const SDL_Event *event) {
  if (event->type == SDL_EVENT_TEXT_INPUT) {
    // The on-screen keyboard's edit context receives the console's own
    // typing while it is up; SDL's copy would type everything twice.
    if (usesSystem) return true;
    if (!isOpen) {
      if (!is_text_input(ui.focused)) return false;
      begin(ui.focused);
    }
    View *view = view_lookup(targetTag);
    if (view) insert(view, event->text.text);
    return true;
  }
  if (event->type != SDL_EVENT_KEY_DOWN || !isOpen) return false;
  View *view = view_lookup(targetTag);
  if (!view) return false;
  switch (event->key.key) {
    case SDLK_BACKSPACE:
      if (!usesSystem) delete_last(view);
      return true;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
      if ((event->key.mod & SDL_KMOD_SHIFT) && view->isMultiline && !usesSystem) insert(view, "\n");
      else end(true);
      return true;
    case SDLK_ESCAPE:
      end(false);
      return true;
    default:
      return false;
  }
}

// Called by keyboard-uwp.cpp from the window's event dispatch, on the UI
// thread; keyboard_frame applies them.
void keyboard_system_changed(const char *utf8) {
  free(systemText);
  systemText = strdup(utf8);
}

void keyboard_system_closed(bool submit) {
  systemState = submit ? SYSTEM_SUBMITTED : SYSTEM_CLOSED;
}
