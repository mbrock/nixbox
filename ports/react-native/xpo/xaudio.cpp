// The audio output behind xpo-audio: one XAudio2 source voice of 48 kHz
// stereo float, refilled from audio.c's mixer whenever a 10 ms buffer ends.
//
// SDL's UWP WASAPI backend never finished opening a device on Xbox Series X:
// it waits for capture-device enumeration and for ActivateAudioInterfaceAsync,
// and one of them did not complete within 10 s, even off the main thread.
// XAudio2 is what UWP games on the console use. xpo_xaudio_start is called on
// a worker thread, so a slow start still never blocks JS.
#include <xaudio2.h>

#include <cstdio>

#include "xpo-internal.h"

namespace {
constexpr UINT32 bufferFrames = 480;  // 10 ms
constexpr int bufferCount = 3;
float buffers[bufferCount][bufferFrames * XPO_AUDIO_CHANNELS];

IXAudio2 *engine;
IXAudio2MasteringVoice *master;
IXAudio2SourceVoice *source;

void submit(float *buffer) {
  xpo_audio_render(buffer, bufferFrames);
  XAUDIO2_BUFFER description{};
  description.AudioBytes = sizeof(buffers[0]);
  description.pAudioData = reinterpret_cast<const BYTE *>(buffer);
  description.pContext = buffer;
  source->SubmitSourceBuffer(&description);
}

// Runs on XAudio2's engine thread.
struct Feeder : IXAudio2VoiceCallback {
  void STDMETHODCALLTYPE OnBufferEnd(void *context) noexcept override { submit(static_cast<float *>(context)); }
  void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
  void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
  void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
  void STDMETHODCALLTYPE OnBufferStart(void *) noexcept override {}
  void STDMETHODCALLTYPE OnLoopEnd(void *) noexcept override {}
  void STDMETHODCALLTYPE OnVoiceError(void *, HRESULT error) noexcept override {
    std::printf("xpo: XAudio2 voice error 0x%08X\n", static_cast<unsigned>(error));
  }
} feeder;
}  // namespace

extern "C" bool xpo_xaudio_start(char *error, size_t capacity) {
  const char *step = "CoInitializeEx";
  HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (result == RPC_E_CHANGED_MODE) result = S_OK;
  if (SUCCEEDED(result)) {
    step = "XAudio2Create";
    result = XAudio2Create(&engine, 0, XAUDIO2_DEFAULT_PROCESSOR);
  }
  if (SUCCEEDED(result)) {
    step = "CreateMasteringVoice";
    result = engine->CreateMasteringVoice(&master, XPO_AUDIO_CHANNELS, XPO_AUDIO_SAMPLE_RATE);
  }
  if (SUCCEEDED(result)) {
    step = "CreateSourceVoice";
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = XPO_AUDIO_CHANNELS;
    format.nSamplesPerSec = XPO_AUDIO_SAMPLE_RATE;
    format.wBitsPerSample = 32;
    format.nBlockAlign = format.nChannels * format.wBitsPerSample / 8;
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    result = engine->CreateSourceVoice(&source, &format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, &feeder);
  }
  if (SUCCEEDED(result)) {
    for (auto &buffer : buffers) submit(buffer);
    step = "Start";
    result = source->Start(0);
  }
  if (FAILED(result)) {
    std::snprintf(error, capacity, "%s failed: 0x%08X", step, static_cast<unsigned>(result));
    std::printf("xpo: audio %s\n", error);
    return false;
  }
  return true;
}
