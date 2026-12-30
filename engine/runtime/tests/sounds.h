// Sounds for tests.

#ifndef MOENGINE_RUNTIME_TESTS_SOUNDS_H_
#define MOENGINE_RUNTIME_TESTS_SOUNDS_H_

#include <cstddef>
#include <string>

namespace moengine {

// A WAV file with 0.1 seconds of the same value, which is `level` / 128.
inline std::string MakeSound(char level = 64) {
  constexpr size_t kSamples = 4800;
  std::string file("RIFF\xa4\x25\0\0WAVEfmt \x10\0\0\0\1\0\1\0", 24);
  file += std::string("\x80\xbb\0\0\0\x77\1\0\2\0\x10\0", 12);
  file += std::string("data\x80\x25\0\0", 8);
  for (size_t i = 0; i < kSamples; ++i) {
    file += '\0';
    file += level;
  }
  return file;
}

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_TESTS_SOUNDS_H_
