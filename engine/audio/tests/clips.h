// Sound files for tests.

#ifndef MOENGINE_AUDIO_TESTS_CLIPS_H_
#define MOENGINE_AUDIO_TESTS_CLIPS_H_

#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <string>

#include "moengine/assets/original_file.h"

namespace moengine {

inline void AppendNumber(std::string& file, uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    file.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
  }
}

// A WAV file with one channel. `sample` returns a value from -1 to 1 for a time
// in seconds.
inline std::string MakeWav(double seconds,
                           const std::function<double(double)>& sample,
                           uint32_t rate = 48'000, uint32_t channels = 1) {
  const auto frames = static_cast<uint32_t>(std::lround(seconds * rate));
  const uint32_t size = frames * channels * 2;
  std::string file = "RIFF";
  AppendNumber(file, 36 + size, 4);
  file += "WAVEfmt ";
  AppendNumber(file, 16, 4);
  AppendNumber(file, 1, 2);  // Whole numbers.
  AppendNumber(file, channels, 2);
  AppendNumber(file, rate, 4);
  AppendNumber(file, rate * channels * 2, 4);
  AppendNumber(file, channels * 2, 2);
  AppendNumber(file, 16, 2);
  file += "data";
  AppendNumber(file, size, 4);
  for (uint32_t i = 0; i < frames; ++i) {
    const auto value = static_cast<int16_t>(
        std::lround(sample(static_cast<double>(i) / rate) * 32'767));
    for (uint32_t channel = 0; channel < channels; ++channel) {
      AppendNumber(file, static_cast<uint16_t>(value), 2);
    }
  }
  return file;
}

// The same as an asset.
inline std::string CookWav(double seconds,
                           const std::function<double(double)>& sample) {
  return EncodeOriginalFile(AssetType::kAudio, MakeWav(seconds, sample));
}

inline double Tone(double time) {
  return 0.5 * std::sin(2 * std::numbers::pi * 440 * time);
}

}  // namespace moengine

#endif  // MOENGINE_AUDIO_TESTS_CLIPS_H_
