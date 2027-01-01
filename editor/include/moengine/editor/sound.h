// Sounds made of tones and noise, so that a game can have some without other
// programs.

#ifndef MOENGINE_EDITOR_SOUND_H_
#define MOENGINE_EDITOR_SOUND_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

enum class Waveform { kSine, kTriangle, kSquare, kSawtooth, kNoise };

struct Tone {
  Waveform wave = Waveform::kSquare;
  float start = 0;
  float duration = 0.2f;
  float frequency = 440;
  std::optional<float> end_frequency;  // The same as `frequency` without it.
  std::string note;                    // Instead of a frequency, such as "C#4".
  float volume = 0.3f;
  float fade = 1;  // How much quieter it is at its end.
  float attack = 0.005f;
  float release = 0.02f;
};

// The content of a .sound.json file.
struct Sound {
  std::vector<Tone> tones;
  std::optional<float> length;  // Up to the end of the last tone without it.
};

void RegisterSoundTypes(TypeRegistry& types);

// In Hz. Notes are "C0" to "B8", with "#" or "b" after the letter. A4 is 440.
StatusOr<float> NoteFrequency(std::string_view note);

// Returns a WAV file with one channel. The fields must be within their ranges.
// The same sound always gives the same file on one platform.
StatusOr<std::string> RenderSound(const Sound& sound);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SOUND_H_
