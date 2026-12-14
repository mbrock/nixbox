// xpo-audio's native half: synthesized tones (playToneAsync) mixed into one
// SDL audio stream. SDL calls the mixer with the stream locked, so the JS
// thread takes the same lock to change voices. The device opens on a worker
// thread started at install: SDL's UWP WASAPI backend blocks until
// ActivateAudioInterfaceAsync completes, which never happened while it
// blocked the host's main thread on Xbox. Until the device is ready,
// audioStart answers false and tones are dropped (they resolve false). audioFinished promises are
// settled from rnx_xpo_tick. This port bundles no .wav assets, so Sound
// reports none (createAsync rejects, as upstream does for a missing asset).
#include <SDL3/SDL.h>

#include "xpo-internal.h"

#define SAMPLE_RATE 48000
#define CHANNELS 2
#define VOICE_COUNT 32
#define WAITER_COUNT 64
#define ATTACK_FRAMES (SAMPLE_RATE * 3 / 1000)
#define RELEASE_FRAMES (SAMPLE_RATE * 8 / 1000)

typedef enum { VOICE_FREE, VOICE_PLAYING, VOICE_ENDED, VOICE_STOPPED } VoiceState;

typedef struct {
  int32_t handle;
  VoiceState state;
  int waveform;
  float frequency, volume, phase;
  uint32_t position, frameCount;
} Voice;

typedef struct {
  int32_t handle;
  XpoPromise promise;
} Waiter;

typedef enum { AUDIO_IDLE, AUDIO_STARTING, AUDIO_READY, AUDIO_FAILED } AudioState;

static SDL_AudioStream *stream;  // set before state becomes AUDIO_READY
static SDL_AtomicInt state;
static Voice voices[VOICE_COUNT];
static Waiter waiters[WAITER_COUNT];
static int waiterCount;
static int32_t nextHandle = 1;
static uint32_t submittedFrameCount, callbackCount;
static float peakLevel;

static float sample(Voice *voice) {
  float phase = voice->phase;
  switch (voice->waveform) {
    case 1: return phase < 0.5f ? 1.0f : -1.0f;
    case 2: return 2.0f * phase - 1.0f;
    case 3: return phase < 0.5f ? 4.0f * phase - 1.0f : 3.0f - 4.0f * phase;
    default: return SDL_sinf(phase * 2.0f * SDL_PI_F);
  }
}

static float envelope(const Voice *voice) {
  uint32_t remaining = voice->frameCount - voice->position;
  float gain = 1;
  if (voice->position < ATTACK_FRAMES) gain = (float)voice->position / ATTACK_FRAMES;
  if (remaining < RELEASE_FRAMES) gain = SDL_min(gain, (float)remaining / RELEASE_FRAMES);
  return gain;
}

static void SDLCALL mix(void *userdata, SDL_AudioStream *audio, int additionalAmount, int totalAmount) {
  float buffer[512 * CHANNELS];
  int frames = additionalAmount / (int)(sizeof(float) * CHANNELS);
  callbackCount++;
  while (frames > 0) {
    int count = SDL_min(frames, 512);
    for (int frame = 0; frame < count; frame++) {
      float value = 0;
      for (int index = 0; index < VOICE_COUNT; index++) {
        Voice *voice = &voices[index];
        if (voice->state != VOICE_PLAYING) continue;
        value += sample(voice) * voice->volume * envelope(voice);
        voice->phase += voice->frequency / SAMPLE_RATE;
        voice->phase -= SDL_floorf(voice->phase);
        if (++voice->position >= voice->frameCount) voice->state = VOICE_ENDED;
      }
      value = SDL_clamp(value, -1.0f, 1.0f);
      peakLevel = SDL_max(peakLevel, SDL_fabsf(value));
      buffer[frame * CHANNELS] = buffer[frame * CHANNELS + 1] = value;
    }
    SDL_PutAudioStreamData(audio, buffer, count * (int)sizeof(float) * CHANNELS);
    submittedFrameCount += count;
    frames -= count;
  }
}

static int SDLCALL open_device(void *unused) {
  SDL_AudioStream *opened = NULL;
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    SDL_Log("xpo: audio unavailable: %s", SDL_GetError());
  } else {
    SDL_AudioSpec spec = {SDL_AUDIO_F32, CHANNELS, SAMPLE_RATE};
    opened = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, mix, NULL);
    if (opened && !SDL_ResumeAudioStreamDevice(opened)) {
      SDL_DestroyAudioStream(opened);
      opened = NULL;
    }
    if (!opened) SDL_Log("xpo: audio device failed: %s", SDL_GetError());
  }
  stream = opened;
  SDL_SetAtomicInt(&state, opened ? AUDIO_READY : AUDIO_FAILED);
  return 0;
}

// Begins opening the device if nobody has; never waits for it.
static bool start(void) {
  if (SDL_CompareAndSwapAtomicInt(&state, AUDIO_IDLE, AUDIO_STARTING)) {
    SDL_Thread *thread = SDL_CreateThread(open_device, "xpo-audio", NULL);
    if (thread) SDL_DetachThread(thread);
    else SDL_SetAtomicInt(&state, AUDIO_FAILED);
  }
  return SDL_GetAtomicInt(&state) == AUDIO_READY;
}

static bool ready(void) { return SDL_GetAtomicInt(&state) == AUDIO_READY; }

// The voice with this handle, if it still has its slot. Call with the lock.
static Voice *find(int32_t handle) {
  for (int index = 0; index < VOICE_COUNT; index++) {
    if (voices[index].state != VOICE_FREE && voices[index].handle == handle) return &voices[index];
  }
  return NULL;
}

static int32_t handle_arg(JSContext *context, JSValueConst value) {
  int32_t handle = -1;
  JS_ToInt32(context, &handle, value);
  return handle;
}

static JSValue js_start(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewBool(context, start());
}

static JSValue js_play_tone(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  double frequency = 0, durationMs = 0, volume = 0;
  int32_t waveform = 0;
  JS_ToFloat64(context, &frequency, argv[0]);
  JS_ToFloat64(context, &durationMs, argv[1]);
  JS_ToFloat64(context, &volume, argv[2]);
  JS_ToInt32(context, &waveform, argv[3]);
  if (!start() || frequency <= 0 || durationMs <= 0) return JS_NewInt32(context, -1);
  SDL_LockAudioStream(stream);
  // A free slot, else the one that ended first; never one still waited on
  // unless every slot is playing.
  Voice *slot = NULL;
  for (int index = 0; index < VOICE_COUNT && !slot; index++) {
    if (voices[index].state == VOICE_FREE) slot = &voices[index];
  }
  for (int index = 0; index < VOICE_COUNT && !slot; index++) {
    if (voices[index].state != VOICE_PLAYING) slot = &voices[index];
  }
  int32_t handle = -1;
  if (slot) {
    handle = nextHandle++;
    *slot = (Voice){handle, VOICE_PLAYING, SDL_clamp(waveform, 0, 3), (float)SDL_min(frequency, SAMPLE_RATE / 2.0),
                    (float)SDL_clamp(volume, 0.0, 1.0), 0, 0, (uint32_t)SDL_min(durationMs, 60000.0) * SAMPLE_RATE / 1000};
  }
  SDL_UnlockAudioStream(stream);
  return JS_NewInt32(context, handle);
}

static JSValue js_finished(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t handle = handle_arg(context, argv[0]);
  XpoPromise promise;
  JSValue result = xpo_promise_create(context, &promise);
  VoiceState state = VOICE_FREE;
  if (ready()) {
    SDL_LockAudioStream(stream);
    Voice *voice = find(handle);
    if (voice) state = voice->state;
    SDL_UnlockAudioStream(stream);
  }
  if (state == VOICE_PLAYING && waiterCount < WAITER_COUNT) {
    waiters[waiterCount++] = (Waiter){handle, promise};
  } else {
    xpo_promise_resolve(context, &promise, JS_NewBool(context, state == VOICE_ENDED));
  }
  return result;
}

static JSValue js_stop(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t handle = handle_arg(context, argv[0]);
  if (!ready()) return JS_UNDEFINED;
  SDL_LockAudioStream(stream);
  Voice *voice = find(handle);
  if (voice && voice->state == VOICE_PLAYING) voice->state = VOICE_STOPPED;
  SDL_UnlockAudioStream(stream);
  return JS_UNDEFINED;
}

static JSValue js_set_volume(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t handle = handle_arg(context, argv[0]);
  double volume = 0;
  JS_ToFloat64(context, &volume, argv[1]);
  if (!ready()) return JS_UNDEFINED;
  SDL_LockAudioStream(stream);
  Voice *voice = find(handle);
  if (voice) voice->volume = (float)SDL_clamp(volume, 0.0, 1.0);
  SDL_UnlockAudioStream(stream);
  return JS_UNDEFINED;
}

static JSValue js_position(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  int32_t handle = handle_arg(context, argv[0]);
  double positionMs = -1;
  if (ready()) {
    SDL_LockAudioStream(stream);
    Voice *voice = find(handle);
    if (voice && voice->state == VOICE_PLAYING) positionMs = voice->position * 1000.0 / SAMPLE_RATE;
    SDL_UnlockAudioStream(stream);
  }
  return JS_NewFloat64(context, positionMs);
}

static JSValue js_sound_info(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NULL;
}

static JSValue js_play_sound(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  return JS_NewInt32(context, -1);
}

// peakLevel is the loudest sample mixed since the previous call.
static JSValue js_stats(JSContext *context, JSValueConst self, int argc, JSValueConst *argv) {
  uint32_t active = 0, submitted = 0, callbacks = 0;
  float peak = 0;
  if (ready()) {
    SDL_LockAudioStream(stream);
    for (int index = 0; index < VOICE_COUNT; index++) active += voices[index].state == VOICE_PLAYING;
    submitted = submittedFrameCount;
    callbacks = callbackCount;
    peak = peakLevel;
    peakLevel = 0;
    SDL_UnlockAudioStream(stream);
  }
  JSValue stats = JS_NewObject(context);
  JS_SetPropertyStr(context, stats, "isRunning", JS_NewBool(context, ready()));
  JS_SetPropertyStr(context, stats, "submittedFrameCount", JS_NewUint32(context, submitted));
  JS_SetPropertyStr(context, stats, "callbackCount", JS_NewUint32(context, callbacks));
  JS_SetPropertyStr(context, stats, "primedFrameCount", JS_NewUint32(context, 0));
  JS_SetPropertyStr(context, stats, "activeVoiceCount", JS_NewUint32(context, active));
  JS_SetPropertyStr(context, stats, "peakLevel", JS_NewFloat64(context, peak));
  JS_SetPropertyStr(context, stats, "sampleRate", JS_NewUint32(context, SAMPLE_RATE));
  return stats;
}

void xpo_audio_install(JSContext *context) {
  start();  // so the device is usually ready by the first tone
  xpo_register(context, "audioStart", js_start, 0);
  xpo_register(context, "audioPlayTone", js_play_tone, 4);
  xpo_register(context, "audioSoundInfo", js_sound_info, 1);
  xpo_register(context, "audioPlaySound", js_play_sound, 3);
  xpo_register(context, "audioFinished", js_finished, 1);
  xpo_register(context, "audioStop", js_stop, 1);
  xpo_register(context, "audioSetVolume", js_set_volume, 2);
  xpo_register(context, "audioPosition", js_position, 1);
  xpo_register(context, "audioStats", js_stats, 0);
}

void xpo_audio_tick(JSContext *context) {
  if (!ready() || waiterCount == 0) return;
  SDL_LockAudioStream(stream);
  VoiceState states[WAITER_COUNT];
  for (int index = 0; index < waiterCount; index++) {
    Voice *voice = find(waiters[index].handle);
    states[index] = voice ? voice->state : VOICE_FREE;
  }
  SDL_UnlockAudioStream(stream);
  // Settle outside the lock: resolving runs no JS now, but keep the mixer free.
  int kept = 0;
  for (int index = 0; index < waiterCount; index++) {
    if (states[index] == VOICE_PLAYING) {
      waiters[kept++] = waiters[index];
    } else {
      xpo_promise_resolve(context, &waiters[index].promise, JS_NewBool(context, states[index] == VOICE_ENDED));
    }
  }
  waiterCount = kept;
}
