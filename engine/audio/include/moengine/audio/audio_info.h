// Checks sound files.

#ifndef MOENGINE_AUDIO_AUDIO_INFO_H_
#define MOENGINE_AUDIO_AUDIO_INFO_H_

#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

struct AudioInfo {
  int channels = 0;
  int sample_rate = 0;  // Of the file.
  double seconds = 0;
};

// Reads a WAV, FLAC, MP3 or Ogg Vorbis file from start to end, and fails if
// something is wrong with it.
StatusOr<AudioInfo> CheckAudioFile(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_AUDIO_AUDIO_INFO_H_
