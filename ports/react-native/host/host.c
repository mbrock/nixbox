// Runs an upstream react-native-xbox-360 app on Xbox UWP: upstream's QuickJS
// runtime, Yoga layout, text, and UI. With RNX_D3D12, ../d3d12 draws it on
// SDL's CoreWindow; otherwise upstream's software rasterizer (gpu-host.c)
// does, shown through an SDL streaming texture. Input comes from
// SDL's gamepad API, plus an optional autoplay.txt script in the package
// ("frame:button,..." as in upstream's app-host), for unattended checks.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu.h"
#include "js-runtime.h"
#include "keyboard/keyboard.h"
#include "network/network.h"
#include "xpo/xpo.h"
#include "ui-binding.h"
#include "ui-commands.h"
#include "ui.h"
#ifdef RNX_D3D12
#include "gpu-d3d12.h"
#endif

#define STICK_DEAD_ZONE 0.24f
#define TRIGGER_THRESHOLD 0.12f
#define AUTOPLAY_HOLD_FRAMES 6

static const char *basePath;

void ui_binding_log(const char *message, const char *stack) {
  printf("JS error: %s\n%s\n", message, stack);
  SDL_Log("JS error: %s", message);
}

#ifndef RNX_D3D12
static SDL_Renderer *renderer;
static SDL_Texture *screen;
static uint8_t pixels[GPU_HEIGHT][GPU_WIDTH][4];

// Called by the patched gpu_end_frame with upstream's float RGBA target.
void rnx_host_present(const float *framebuffer) {
  for (uint32_t index = 0; index < GPU_WIDTH * GPU_HEIGHT * 4; index++) {
    float value = framebuffer[index];
    value = value < 0 ? 0 : value > 1 ? 1 : value;
    (&pixels[0][0][0])[index] = (uint8_t)(value * 255.0f + 0.5f);
  }
  SDL_UpdateTexture(screen, NULL, pixels, GPU_WIDTH * 4);
}
#endif

static void *read_file(const char *name, size_t *size) {
  char path[1024];
  SDL_snprintf(path, sizeof(path), "%s%s", basePath, name);
  void *bytes = SDL_LoadFile(path, size);
  if (!bytes) SDL_Log("missing %s: %s", path, SDL_GetError());
  return bytes;
}

static void register_images(void) {
  size_t size = 0;
  char *list = read_file("images.txt", &size);
  if (!list) return;
  char *line = list;
  for (;;) {
    UiImageAsset asset = {0};
    char file[256];
    if (sscanf(line, "%u %u %u %255s", &asset.id, &asset.width, &asset.height, file) == 4) {
      size_t imageSize = 0;
      asset.rgba = read_file(file, &imageSize);
      if (asset.rgba && imageSize == (size_t)asset.width * asset.height * 4) ui_register_image(&asset);
    }
    line = strchr(line, '\n');
    if (!line) break;
    line++;
  }
}

static float stick(SDL_Gamepad *gamepad, SDL_GamepadAxis axis) {
  float value = SDL_GetGamepadAxis(gamepad, axis) / 32767.0f;
  float magnitude = SDL_fabsf(value);
  if (magnitude < STICK_DEAD_ZONE) return 0;
  magnitude = SDL_min((magnitude - STICK_DEAD_ZONE) / (1 - STICK_DEAD_ZONE), 1.0f);
  return value < 0 ? -magnitude : magnitude;
}

static void read_gamepad(SDL_Gamepad *gamepad, UiGamepad *state) {
  static const struct {
    SDL_GamepadButton button;
    uint32_t mask;
  } buttons[] = {
      {SDL_GAMEPAD_BUTTON_DPAD_UP, UI_PAD_UP},
      {SDL_GAMEPAD_BUTTON_DPAD_DOWN, UI_PAD_DOWN},
      {SDL_GAMEPAD_BUTTON_DPAD_LEFT, UI_PAD_LEFT},
      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, UI_PAD_RIGHT},
      {SDL_GAMEPAD_BUTTON_START, UI_PAD_START},
      {SDL_GAMEPAD_BUTTON_BACK, UI_PAD_BACK},
      {SDL_GAMEPAD_BUTTON_LEFT_STICK, UI_PAD_LEFT_THUMB},
      {SDL_GAMEPAD_BUTTON_RIGHT_STICK, UI_PAD_RIGHT_THUMB},
      {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, UI_PAD_LEFT_SHOULDER},
      {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, UI_PAD_RIGHT_SHOULDER},
      {SDL_GAMEPAD_BUTTON_SOUTH, UI_PAD_A},
      {SDL_GAMEPAD_BUTTON_EAST, UI_PAD_B},
      {SDL_GAMEPAD_BUTTON_WEST, UI_PAD_X},
      {SDL_GAMEPAD_BUTTON_NORTH, UI_PAD_Y},
  };
  for (size_t index = 0; index < SDL_arraysize(buttons); index++) {
    if (SDL_GetGamepadButton(gamepad, buttons[index].button)) state->buttons |= buttons[index].mask;
  }
  // XInput's convention, which upstream's UI expects: up is positive.
  state->leftStickX = stick(gamepad, SDL_GAMEPAD_AXIS_LEFTX);
  state->leftStickY = -stick(gamepad, SDL_GAMEPAD_AXIS_LEFTY);
  state->rightStickX = stick(gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
  state->rightStickY = -stick(gamepad, SDL_GAMEPAD_AXIS_RIGHTY);
  state->leftTrigger = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0f;
  state->rightTrigger = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0f;
  if (state->leftTrigger > TRIGGER_THRESHOLD) state->buttons |= UI_PAD_LEFT_TRIGGER;
  if (state->rightTrigger > TRIGGER_THRESHOLD) state->buttons |= UI_PAD_RIGHT_TRIGGER;
}

// Script frames are 1/60 s since start, as on upstream's 60 fps hosts. Each
// step is held for at least one real frame, however slowly frames come.
typedef struct {
  double at;
  uint32_t mask;
  int pressedFrame;
} AutoplayStep;

static AutoplayStep autoplay[256];
static int autoplayCount;

static void autoplay_parse(const char *script) {
  static const char *names[] = {"up", "down", "left", "right", "start", "back", "ls", "rs", "lb", "rb", "", "", "a", "b", "x", "y", "lt", "rt"};
  const char *cursor = script;
  while (cursor && *cursor && autoplayCount < (int)SDL_arraysize(autoplay)) {
    int at = 0, consumed = 0;
    char name[32];
    if (sscanf(cursor, " %d:%31[^,\n ]%n", &at, name, &consumed) < 2) break;
    AutoplayStep step = {at, 0, -1};
    for (uint32_t bit = 0; bit < SDL_arraysize(names); bit++) {
      if (names[bit][0] && strcmp(names[bit], name) == 0) step.mask = 1u << bit;
    }
    autoplay[autoplayCount++] = step;
    cursor += consumed;
    while (*cursor == ',' || *cursor == '\n' || *cursor == ' ') cursor++;
  }
}

static uint32_t autoplay_buttons(double elapsedMs, int frame) {
  double now = elapsedMs * 60.0 / 1000.0;
  uint32_t mask = 0;
  for (int index = 0; index < autoplayCount; index++) {
    AutoplayStep *step = &autoplay[index];
    if (step->pressedFrame < 0 && now >= step->at) step->pressedFrame = frame;
    if (step->pressedFrame == frame || (step->pressedFrame >= 0 && now < step->at + AUTOPLAY_HOLD_FRAMES)) mask |= step->mask;
  }
  return mask;
}

int rnx_main(void) {
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return 1;
  basePath = SDL_GetBasePath();
  // QuickJS prints uncaught exceptions to stdout: keep them in LocalState.
  char *prefPath = SDL_GetPrefPath("nixbox", "react-native");
  if (prefPath) {
    char logPath[1024];
    SDL_snprintf(logPath, sizeof(logPath), "%srnx.log", prefPath);
    // Unbuffered: the UCRT takes _IOLBF as full buffering, which loses the
    // log when the app dies.
    if (freopen(logPath, "w", stdout)) setvbuf(stdout, NULL, _IONBF, 0);
  }

#ifdef RNX_D3D12
  // SDL keeps the window, its events, and the gamepad; the backend owns the
  // swap chain, so no SDL renderer may present to the same window.
  SDL_Window *window = SDL_CreateWindow("React Native", 1920, 1080, SDL_WINDOW_FULLSCREEN);
  void *coreWindow = window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WINRT_WINDOW_POINTER, NULL) : NULL;
  if (!coreWindow) {
    printf("window: %s\n", SDL_GetError());
    return 1;
  }
  gpu_d3d12_set_core_window(coreWindow);
#else
  SDL_Window *window = NULL;
  if (!SDL_CreateWindowAndRenderer("React Native", 1920, 1080, SDL_WINDOW_FULLSCREEN, &window, &renderer)) {
    printf("window: %s\n", SDL_GetError());
    return 1;
  }
  SDL_SetRenderVSync(renderer, 1);
  screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, GPU_WIDTH, GPU_HEIGHT);
  SDL_SetTextureScaleMode(screen, SDL_SCALEMODE_LINEAR);
#endif

  size_t size = 0;
  static const struct {
    const char *family;
    uint16_t weight;
    const char *file;
  } fontFiles[] = {
      {"Inter", 400, "fonts/Inter-Regular.ttf"},
      {"Inter", 500, "fonts/Inter-Medium.ttf"},
      {"Inter", 600, "fonts/Inter-SemiBold.ttf"},
      {"Inter", 700, "fonts/Inter-Bold.ttf"},
      {"JetBrains Mono", 400, "fonts/JetBrainsMono-Regular.ttf"},
      {"lucide", 400, "fonts/lucide.ttf"},
  };
  UiFont fonts[SDL_arraysize(fontFiles)];
  for (size_t index = 0; index < SDL_arraysize(fontFiles); index++) {
    fonts[index] = (UiFont){fontFiles[index].family, fontFiles[index].weight, false, read_file(fontFiles[index].file, &size)};
  }

  gpu_init();
  ui_init(fonts, SDL_arraysize(fonts));
  register_images();
  char autoplayPath[1024];
  SDL_snprintf(autoplayPath, sizeof(autoplayPath), "%sautoplay.txt", basePath);
  char *script = SDL_GetPathInfo(autoplayPath, NULL) ? SDL_LoadFile(autoplayPath, &size) : NULL;
  autoplay_parse(script);

  JsRuntime *runtime = js_runtime_create((JsRuntimeOptions){256u * 1024 * 1024, 1024u * 1024});
  JSContext *context = js_runtime_context(runtime);
  ui_binding_install(context);
  rnx_xpo_install(context);
  rnx_network_install(context);
  char *bundle = read_file("index.bundle.js", &size);
  double started = js_runtime_now();
  if (!bundle || !js_runtime_eval(runtime, bundle, size, "index.bundle.js")) {
    printf("bundle failed to evaluate\n");
    return 1;
  }
  SDL_free(bundle);
  printf("bundle evaluated in %.1f ms (%zu bytes)\n", js_runtime_now() - started, size);
  js_runtime_tick(runtime, js_runtime_now());
  ui_commands_publish();

  SDL_Gamepad *gamepad = NULL;
  double loopStart = js_runtime_now();
  for (int frame = 0;; frame++) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (keyboard_event(&event)) continue;
      if (event.type == SDL_EVENT_QUIT) return 0;
      if (event.type == SDL_EVENT_GAMEPAD_ADDED && !gamepad) gamepad = SDL_OpenGamepad(event.gdevice.which);
      if (event.type == SDL_EVENT_GAMEPAD_REMOVED && gamepad && event.gdevice.which == SDL_GetGamepadID(gamepad)) {
        SDL_CloseGamepad(gamepad);
        gamepad = NULL;
      }
    }
    UiGamepad state = {0};
    double now = js_runtime_now();
    if (!keyboard_captures_gamepad()) {
      if (gamepad) read_gamepad(gamepad, &state);
      state.buttons |= autoplay_buttons(now - loopStart, frame);
    }
    ui_commands_apply();
    ui_frame(now, &state);
    if (ui_needs_render()) ui_render();
    ui_binding_dispatch(context);
    rnx_xpo_tick(gamepad);
    rnx_network_tick(context);
    js_runtime_tick(runtime, js_runtime_now());
    ui_commands_publish();

#ifdef RNX_D3D12
    const char *error = gpu_d3d12_error();
    if (error) {
      printf("Direct3D 12 stopped: %s\n", error);
      return 1;
    }
    gpu_wait_vblank();
#else
    SDL_RenderClear(renderer);
    SDL_RenderTexture(renderer, screen, NULL, NULL);
    SDL_RenderPresent(renderer);
#endif
  }
}
