// Shared between the Xpo modules. Files that include quickjs.h keep
// <windows.h> out (its TRUE/FALSE macros clash with QuickJS); the Win32 and
// WinRT work lives in files.c and platform.cpp behind these plain C calls.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// files.c: whole-file I/O on DPAPI-protected files.
typedef enum {
  XPO_FILE_OK,
  XPO_FILE_MISSING,
  XPO_FILE_DENIED,
  XPO_FILE_IO,
  XPO_FILE_CORRUPT,      // not a protected file, or DPAPI refused to open it
  XPO_FILE_UNPROTECTED,  // DPAPI could not protect the data; nothing written
} XpoFileStatus;

typedef struct {
  bool exists;
  bool isDirectory;
  double size;              // plaintext bytes for a protected file
  double modificationTime;  // ms since the Unix epoch
} XpoFileInfo;

XpoFileStatus xpo_file_read(const char *path, char **data, size_t *length);  // free() *data
XpoFileStatus xpo_file_write(const char *path, const char *data, size_t length);
XpoFileStatus xpo_file_delete(const char *path, bool *existed);
XpoFileStatus xpo_file_info(const char *path, XpoFileInfo *info);
bool xpo_directory_create(const char *path);
const char *xpo_file_status_name(XpoFileStatus status);
uint32_t xpo_file_last_error(void);

// audio.c and xaudio.cpp: the mixer and the output that pulls from it.
#define XPO_AUDIO_SAMPLE_RATE 48000
#define XPO_AUDIO_CHANNELS 2
void xpo_audio_render(float *buffer, int frames);  // interleaved stereo
bool xpo_xaudio_start(char *error, size_t capacity);
const char *xpo_audio_error(void);  // "" once running

// platform.cpp: WinRT queries.
typedef struct {
  int signInState;  // 0 signed out, 1 locally, 2 to Xbox Live
  char gamertag[64];
  char xuid[32];
} XpoUser;

void xpo_platform_start(void);  // begins the user query on a worker thread
bool xpo_platform_user(int index, XpoUser *user);
void xpo_platform_os_version(char *version, size_t capacity);
void xpo_platform_device_family(char *family, size_t capacity);
void xpo_platform_locale(char *language, size_t languageCapacity, char *region, size_t regionCapacity);
double xpo_platform_free_memory(void);
uint32_t xpo_platform_ethernet_link(void);

#ifdef __cplusplus
}
#endif

#ifndef __cplusplus
#include "quickjs.h"

typedef struct SDL_Gamepad SDL_Gamepad;

typedef struct {
  JSValue resolve;
  JSValue reject;
} XpoPromise;

JSValue xpo_promise_create(JSContext *context, XpoPromise *promise);
void xpo_promise_resolve(JSContext *context, XpoPromise *promise, JSValue value);
void xpo_promise_reject(JSContext *context, XpoPromise *promise, const char *code, const char *message);
void xpo_register(JSContext *context, const char *name, JSCFunction *function, int argumentCount);

void xpo_storage_install(JSContext *context);
void xpo_haptics_install(JSContext *context);
void xpo_haptics_tick(SDL_Gamepad *gamepad);
void xpo_audio_install(JSContext *context);
void xpo_audio_tick(JSContext *context);
void xpo_device_install(JSContext *context);

// For checks: the result of the last rumble the tick applied.
typedef enum { XPO_RUMBLE_NONE, XPO_RUMBLE_OK, XPO_RUMBLE_FAILED, XPO_RUMBLE_NO_GAMEPAD } XpoRumbleResult;
XpoRumbleResult xpo_haptics_last_result(void);
#endif
