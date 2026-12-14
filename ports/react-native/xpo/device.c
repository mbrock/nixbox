// xpo-device's native half. Upstream's fields describe an Xbox 360; this
// fills them from the UWP console: the OS version stands in for the kernel
// version, the device family ("Windows.Xbox") for the dashboard version, and
// the user's locale is mapped onto upstream's language and region indexes.
#include <SDL3/SDL.h>

#include "xpo-internal.h"

// Positions in upstream's LANGUAGES and REGIONS tables (xpo-device/src),
// which follow the Xbox 360's language and country settings.
static const char *const languages[] = {"", "en", "ja", "de", "fr", "es", "it", "ko", "zh-TW", "pt", "zh-CN", "pl", "ru", "sv", "tr", "nb", "nl"};
static const char *const regions[] = {
    "ZZ", "AU", "AT", "BE", "BR", "CA", "CL", "CN", "CO", "CZ", "DK", "FI", "FR", "DE", "GR", "HK", "HU", "IN", "IE", "IT", "JP", "KR",
    "MX", "NL", "NZ", "NO", "PL", "PT", "SG", "SK", "ZA", "ES", "SE", "CH", "TW", "GB", "US", "RU", "ZZ", "TR", "AR", "SA", "IL", "AE",
};

// tag is a BCP 47 language tag ("en-US", "zh-Hant-TW", "nb"), country the
// home region ("US").
static void locale_indexes(int *language, int *region) {
  char tag[64], country[16];
  xpo_platform_locale(tag, sizeof(tag), country, sizeof(country));
  *language = 0;
  *region = 0;
  char code[8] = {0};
  SDL_strlcpy(code, tag, sizeof(code));
  char *dash = SDL_strchr(code, '-');
  if (dash) *dash = 0;
  char name[8] = {0};
  if (SDL_strcasecmp(code, "zh") == 0) {
    bool isTraditional = SDL_strstr(tag, "Hant") || SDL_strstr(tag, "-TW") || SDL_strstr(tag, "-HK") || SDL_strstr(tag, "-MO");
    SDL_strlcpy(name, isTraditional ? "zh-TW" : "zh-CN", sizeof(name));
  } else {
    SDL_strlcpy(name, SDL_strcasecmp(code, "no") == 0 || SDL_strcasecmp(code, "nn") == 0 ? "nb" : code, sizeof(name));
  }
  for (int index = 1; index < (int)SDL_arraysize(languages); index++) {
    if (SDL_strcasecmp(name, languages[index]) == 0) *language = index;
  }
  for (int index = 1; index < (int)SDL_arraysize(regions); index++) {
    if (SDL_strcasecmp(country, regions[index]) == 0 && SDL_strcmp(regions[index], "ZZ") != 0) *region = index;
  }
}

static void set_number(JSContext *context, JSValue object, const char *name, double value) {
  JS_SetPropertyStr(context, object, name, JS_NewFloat64(context, value));
}

static void set_bool(JSContext *context, JSValue object, const char *name, bool value) {
  JS_SetPropertyStr(context, object, name, JS_NewBool(context, value));
}

static JSValue video_mode(JSContext *context) {
  const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
  int width = mode ? mode->w : 0, height = mode ? mode->h : 0;
  JSValue value = JS_NewObject(context);
  set_number(context, value, "width", width);
  set_number(context, value, "height", height);
  set_number(context, value, "refreshRate", mode ? mode->refresh_rate : 0);
  set_number(context, value, "standard", 0);
  set_bool(context, value, "isInterlaced", false);
  set_bool(context, value, "isWidescreen", width * 3 > height * 4);
  set_bool(context, value, "isHighDefinition", height >= 720);
  return value;
}

static JSValue js_constants(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  char version[32], family[64];
  xpo_platform_os_version(version, sizeof(version));
  xpo_platform_device_family(family, sizeof(family));
  int language, region;
  locale_indexes(&language, &region);
  JSValue constants = JS_NewObject(context);
  JS_SetPropertyStr(context, constants, "kernelVersion", JS_NewString(context, version));
  JS_SetPropertyStr(context, constants, "dashboardVersion", family[0] ? JS_NewString(context, family) : JS_NULL);
  set_bool(context, constants, "isEmulator", false);
  set_number(context, constants, "titleId", 0);
  set_number(context, constants, "hardwareFlags", 0);
  set_number(context, constants, "processorCount", SDL_GetNumLogicalCPUCores());
  set_number(context, constants, "totalMemory", SDL_GetSystemRAM() * 1048576.0);
  set_number(context, constants, "language", language);
  set_number(context, constants, "locale", region);
  JS_SetPropertyStr(context, constants, "videoMode", video_mode(context));
  return constants;
}

static JSValue js_user(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t index = 0;
  JS_ToInt32(context, &index, argv[0]);
  XpoUser user = {0};
  bool found = index >= 0 && xpo_platform_user(index, &user);
  JSValue value = JS_NewObject(context);
  set_number(context, value, "signInState", found ? user.signInState : 0);
  JS_SetPropertyStr(context, value, "gamertag", found && user.gamertag[0] ? JS_NewString(context, user.gamertag) : JS_NULL);
  JS_SetPropertyStr(context, value, "xuid", found && user.xuid[0] ? JS_NewString(context, user.xuid) : JS_NULL);
  return value;
}

static JSValue js_free_memory(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewFloat64(context, xpo_platform_free_memory());
}

static JSValue js_ethernet_link(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewUint32(context, xpo_platform_ethernet_link());
}

void xpo_device_install(JSContext *context) {
  xpo_register(context, "deviceConstants", js_constants, 0);
  xpo_register(context, "deviceUser", js_user, 1);
  xpo_register(context, "deviceFreeMemory", js_free_memory, 0);
  xpo_register(context, "deviceEthernetLink", js_ethernet_link, 0);
}
