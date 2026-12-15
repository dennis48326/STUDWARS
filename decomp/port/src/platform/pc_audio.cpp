#include "platform/pc_audio.hpp"

#include "platform/pc_frame.hpp"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include <cstdio>
#include <cstdlib>

namespace lsw {

struct PcAudioStream {
  SDL_AudioStream* s = nullptr;
};

namespace {
SDL_AudioDeviceID g_dev = 0;
}

bool PcAudioOpen() {
  if (g_dev) return true;
  if (PcHeadless() || std::getenv("LSW_NO_AUDIO")) return false;
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    std::fprintf(stderr, "[audio] SDL audio init failed: %s\n", SDL_GetError());
    return false;
  }
  g_dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
  if (!g_dev) {
    std::fprintf(stderr, "[audio] no playback device: %s\n", SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return false;
  }
  return true;
}

void PcAudioClose() {
  if (!g_dev) return;
  SDL_CloseAudioDevice(g_dev);
  g_dev = 0;
  SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool PcAudioActive() { return g_dev != 0; }

PcAudioStream* PcAudioStreamCreate(int rate) {
  if (!g_dev) return nullptr;
  const SDL_AudioSpec src{SDL_AUDIO_F32, 2, rate};
  SDL_AudioSpec dst{};
  if (!SDL_GetAudioDeviceFormat(g_dev, &dst, nullptr)) return nullptr;
  SDL_AudioStream* s = SDL_CreateAudioStream(&src, &dst);
  if (!s) return nullptr;
  if (!SDL_BindAudioStream(g_dev, s)) {
    SDL_DestroyAudioStream(s);
    return nullptr;
  }
  return new PcAudioStream{s};
}

void PcAudioStreamDestroy(PcAudioStream* s) {
  if (!s) return;
  SDL_DestroyAudioStream(s->s);  // (unbinds)
  delete s;
}

void PcAudioStreamPut(PcAudioStream* s, const float* frames, int count) {
  if (s && count > 0) SDL_PutAudioStreamData(s->s, frames, count * 2 * int(sizeof(float)));
}

int PcAudioStreamQueued(PcAudioStream* s) {
  if (!s) return 0;
  const int b = SDL_GetAudioStreamQueued(s->s);
  return b > 0 ? b / (2 * int(sizeof(float))) : 0;
}

void PcAudioStreamClear(PcAudioStream* s) {
  if (s) SDL_ClearAudioStream(s->s);
}

}  // namespace lsw
