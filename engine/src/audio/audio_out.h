// SDL3 playback: opens the default device as a 44.1 kHz stereo stream and pulls the mixer from SDL's audio
// thread. Failure to open a device is not fatal: the game just runs silent.
#pragma once
#include <string>

#include "mixer.h"

struct SDL_AudioStream;

namespace thps::audio {

class AudioOut {
 public:
  ~AudioOut() { close(); }
  bool open(Mixer* mixer, std::string* err);
  void close();
  void pause(bool paused);
  bool is_open() const { return stream_ != nullptr; }

 private:
  SDL_AudioStream* stream_ = nullptr;
};

}  // namespace thps::audio
