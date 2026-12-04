#include "audio_out.h"

#include <SDL3/SDL.h>

#include <vector>

namespace thps::audio {
namespace {

void SDLCALL pull(void* user, SDL_AudioStream* stream, int additional, int /*total*/) {
  auto* mixer = static_cast<Mixer*>(user);
  std::vector<int16_t> buf(2048 * 2);
  while (additional > 0) {
    const int frames = std::min<int>(2048, (additional + 3) / 4);
    mixer->render(buf.data(), frames);
    SDL_PutAudioStreamData(stream, buf.data(), frames * 4);
    additional -= frames * 4;
  }
}

}  // namespace

bool AudioOut::open(Mixer* mixer, std::string* err) {
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    if (err) *err = SDL_GetError();
    return false;
  }
  SDL_AudioSpec spec{};
  spec.format = SDL_AUDIO_S16;
  spec.channels = 2;
  spec.freq = kSampleRate;
  stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, pull, mixer);
  if (!stream_) {
    if (err) *err = SDL_GetError();
    return false;
  }
  SDL_ResumeAudioStreamDevice(stream_);
  return true;
}

void AudioOut::close() {
  if (stream_) SDL_DestroyAudioStream(stream_);
  stream_ = nullptr;
}

void AudioOut::pause(bool paused) {
  if (!stream_) return;
  if (paused) SDL_PauseAudioStreamDevice(stream_);
  else SDL_ResumeAudioStreamDevice(stream_);
}

}  // namespace thps::audio
