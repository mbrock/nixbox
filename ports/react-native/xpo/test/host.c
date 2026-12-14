// Test host for the Xpo modules: runs checks.bundle.js (upstream's xpo
// packages plus checks.ts) in upstream's QuickJS runtime, calling
// rnx_xpo_install and rnx_xpo_tick as the React Native host does. Results go
// to LocalState/nixbox/xpo-test/report.txt and on screen.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "js-runtime.h"
#include "xpo-internal.h"
#include "xpo.h"

#define MAX_LINES 48

static char lines[MAX_LINES][200];
static int lineCount, checks, failed, frameCount;
static bool isDone;
static char reportPath[1024];

static void add_line(const char *text) {
  if (lineCount < MAX_LINES) SDL_strlcpy(lines[lineCount++], text, sizeof(lines[0]));
  FILE *file = fopen(reportPath, "a");
  if (file) {
    fprintf(file, "%s\n", text);
    fclose(file);
  }
}

static JSValue js_report(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  const char *name = JS_ToCString(context, argv[0]);
  const char *detail = argc > 2 && JS_IsString(argv[2]) ? JS_ToCString(context, argv[2]) : NULL;
  bool ok = JS_ToBool(context, argv[1]);
  char line[200];
  SDL_snprintf(line, sizeof(line), "%s %s%s%s", ok ? "PASS" : "FAIL", name ? name : "?", detail && detail[0] ? ": " : "", detail ? detail : "");
  checks++;
  failed += !ok;
  add_line(line);
  JS_FreeCString(context, name);
  JS_FreeCString(context, detail);
  return JS_UNDEFINED;
}

static JSValue js_note(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  const char *text = JS_ToCString(context, argv[0]);
  add_line(text ? text : "");
  JS_FreeCString(context, text);
  return JS_UNDEFINED;
}

// Whether the file's bytes on disk contain the text: proves encryption.
static JSValue js_raw_contains(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  const char *path = JS_ToCString(context, argv[0]);
  const char *needle = JS_ToCString(context, argv[1]);
  size_t size = 0;
  char *bytes = path ? SDL_LoadFile(path, &size) : NULL;
  bool found = !bytes || !needle;  // unreadable counts as a failure
  for (size_t index = 0; bytes && needle && index + strlen(needle) <= size; index++) {
    if (memcmp(bytes + index, needle, strlen(needle)) == 0) found = true;
  }
  SDL_free(bytes);
  JS_FreeCString(context, path);
  JS_FreeCString(context, needle);
  return JS_NewBool(context, found);
}

static JSValue js_rumble_result(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewInt32(context, xpo_haptics_last_result());
}

static JSValue js_frames(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewInt32(context, frameCount);
}

static JSValue js_audio_error(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewString(context, xpo_audio_error());
}

static JSValue js_done(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  char line[64];
  SDL_snprintf(line, sizeof(line), "COMPLETE: %d checks, %d failed", checks, failed);
  add_line(line);
  isDone = true;
  return JS_UNDEFINED;
}

int xpo_test_main(void) {
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return 1;
  char *pref = SDL_GetPrefPath("nixbox", "xpo-test");
  if (!pref) return 1;
  SDL_snprintf(reportPath, sizeof(reportPath), "%sreport.txt", pref);
  char logPath[1024];
  SDL_snprintf(logPath, sizeof(logPath), "%sxpo.log", pref);
  SDL_free(pref);
  if (freopen(logPath, "w", stdout)) setvbuf(stdout, NULL, _IONBF, 0);
  FILE *fresh = fopen(reportPath, "w");
  if (fresh) fclose(fresh);

  SDL_Window *window = NULL;
  SDL_Renderer *renderer = NULL;
  if (!SDL_CreateWindowAndRenderer("Xpo modules", 1920, 1080, SDL_WINDOW_FULLSCREEN, &window, &renderer)) return 1;
  SDL_SetRenderVSync(renderer, 1);

  JsRuntime *runtime = js_runtime_create((JsRuntimeOptions){64u * 1024 * 1024, 1024u * 1024});
  JSContext *context = js_runtime_context(runtime);
  rnx_xpo_install(context);
  js_runtime_register_function(runtime, "__test", "report", js_report, 3);
  js_runtime_register_function(runtime, "__test", "note", js_note, 1);
  js_runtime_register_function(runtime, "__test", "rawContains", js_raw_contains, 2);
  js_runtime_register_function(runtime, "__test", "rumbleResult", js_rumble_result, 0);
  js_runtime_register_function(runtime, "__test", "done", js_done, 0);
  js_runtime_register_function(runtime, "__test", "frames", js_frames, 0);
  js_runtime_register_function(runtime, "__test", "audioError", js_audio_error, 0);

  SDL_Gamepad *gamepad = NULL;
  int count = 0;
  SDL_JoystickID *ids = SDL_GetGamepads(&count);
  if (ids && count > 0) gamepad = SDL_OpenGamepad(ids[0]);
  SDL_free(ids);

  char bundlePath[1024];
  SDL_snprintf(bundlePath, sizeof(bundlePath), "%schecks.bundle.js", SDL_GetBasePath());
  size_t size = 0;
  char *bundle = SDL_LoadFile(bundlePath, &size);
  if (!bundle || !js_runtime_eval(runtime, bundle, size, "checks.bundle.js")) add_line("FAIL bundle did not evaluate");

  for (;;) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT) return 0;
      if (event.type == SDL_EVENT_GAMEPAD_ADDED && !gamepad) gamepad = SDL_OpenGamepad(event.gdevice.which);
      if (event.type == SDL_EVENT_GAMEPAD_REMOVED && gamepad && event.gdevice.which == SDL_GetGamepadID(gamepad)) {
        SDL_CloseGamepad(gamepad);
        gamepad = NULL;
      }
    }
    rnx_xpo_tick(gamepad);
    js_runtime_tick(runtime, js_runtime_now());

    SDL_SetRenderDrawColorFloat(renderer, 0.04f, 0.06f, 0.09f, 1);
    SDL_RenderClear(renderer);
    SDL_SetRenderScale(renderer, 2, 2);
    SDL_SetRenderDrawColorFloat(renderer, 0.4f, 0.8f, 1, 1);
    SDL_RenderDebugText(renderer, 24, 20, isDone ? "Xpo modules on Xbox" : "Xpo modules on Xbox (running)");
    SDL_SetRenderScale(renderer, 1.5f, 1.5f);
    for (int index = 0; index < lineCount; index++) {
      if (!strncmp(lines[index], "PASS", 4)) SDL_SetRenderDrawColorFloat(renderer, 0.45f, 0.9f, 0.65f, 1);
      else if (!strncmp(lines[index], "FAIL", 4)) SDL_SetRenderDrawColorFloat(renderer, 1, 0.4f, 0.35f, 1);
      else SDL_SetRenderDrawColorFloat(renderer, 0.9f, 0.93f, 0.96f, 1);
      SDL_RenderDebugText(renderer, 32, 64 + index * 20, lines[index]);
    }
    SDL_SetRenderScale(renderer, 1, 1);
    SDL_RenderPresent(renderer);
    frameCount++;
  }
}
