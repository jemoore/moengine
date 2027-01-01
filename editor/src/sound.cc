#include "moengine/editor/sound.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <utility>

namespace moengine {
namespace {

constexpr int kSampleRate = 48000;
constexpr double kMaxSeconds = 120;
// Of all tones together, so that a small file cannot keep the editor busy.
constexpr double kMaxToneSeconds = 1800;
constexpr size_t kMaxTones = 10000;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

double SecondsOf(const Sound& sound) {
  if (sound.length) return *sound.length;
  double end = 0;
  for (const Tone& tone : sound.tones) {
    end = std::max(end, double{tone.start} + double{tone.duration});
  }
  return end;
}

// Takes the sharpness from a jump, which would otherwise be heard as wrong
// tones. `phase` is the distance after the jump, and `step` that of a sample.
double Soften(double phase, double step) {
  if (phase < step) {
    const double x = phase / step;
    return x + x - x * x - 1;
  }
  if (phase > 1 - step) {
    const double x = (phase - 1) / step;
    return x * x + x + x + 1;
  }
  return 0;
}

// Random numbers that are the same everywhere (xorshift).
class Noise {
 public:
  explicit Noise(uint32_t seed) : state_(seed * 2654435761U + 1) {}

  double Next() {
    state_ ^= state_ << 13U;
    state_ ^= state_ >> 17U;
    state_ ^= state_ << 5U;
    return static_cast<double>(state_) / 2147483648.0 - 1;
  }

 private:
  uint32_t state_;
};

double WaveAt(Waveform wave, double phase, double step) {
  switch (wave) {
    case Waveform::kSine:
      return std::sin(phase * 2 * std::numbers::pi);
    case Waveform::kTriangle:
      return 4 * std::abs(phase - 0.5) - 1;
    case Waveform::kSquare:
      return (phase < 0.5 ? 1 : -1) + Soften(phase, step) -
             Soften(std::fmod(phase + 0.5, 1), step);
    case Waveform::kSawtooth:
      return 2 * phase - 1 - Soften(phase, step);
    case Waveform::kNoise:
      break;
  }
  return 0;
}

void AddTone(const Tone& tone, double from, double to, uint32_t seed,
             std::vector<float>& samples) {
  const auto first =
      static_cast<size_t>(std::llround(double{tone.start} * kSampleRate));
  const auto count =
      static_cast<size_t>(std::llround(double{tone.duration} * kSampleRate));
  Noise noise(seed);
  double phase = 0;
  double random = noise.Next();
  for (size_t i = 0; i < count && first + i < samples.size(); ++i) {
    const double time = static_cast<double>(i) / kSampleRate;
    const double part = static_cast<double>(i) / static_cast<double>(count);
    const double left = tone.duration - time;
    double volume = tone.volume * (1 - part * tone.fade);
    if (time < tone.attack) volume *= time / tone.attack;
    if (left < tone.release) volume *= left / tone.release;
    // Ears hear steps of the same factor as equal.
    const double step = from * std::pow(to / from, part) / kSampleRate;
    const double value =
        tone.wave == Waveform::kNoise ? random : WaveAt(tone.wave, phase, step);
    samples[first + i] += static_cast<float>(value * volume);
    phase += step;
    if (phase >= 1) {
      phase -= 1;
      random = noise.Next();
    }
  }
}

void AppendNumber(std::string& bytes, uint32_t value, int size) {
  for (int i = 0; i < size; ++i) {
    bytes +=
        static_cast<char>((value >> (8U * static_cast<uint32_t>(i))) & 0xFFU);
  }
}

std::string EncodeWav(const std::vector<float>& samples) {
  const auto bytes = static_cast<uint32_t>(samples.size() * 2);
  std::string file = "RIFF";
  file.reserve(44 + size_t{bytes});
  AppendNumber(file, 36 + bytes, 4);
  file += "WAVEfmt ";
  AppendNumber(file, 16, 4);  // Size of the format.
  AppendNumber(file, 1, 2);   // Not compressed.
  AppendNumber(file, 1, 2);   // Channels.
  AppendNumber(file, kSampleRate, 4);
  AppendNumber(file, kSampleRate * 2, 4);  // Bytes per second.
  AppendNumber(file, 2, 2);                // Bytes per sample.
  AppendNumber(file, 16, 2);               // Bits per sample.
  file += "data";
  AppendNumber(file, bytes, 4);
  for (const float sample : samples) {
    const auto value = static_cast<int16_t>(std::lround(sample * 32767));
    AppendNumber(file, static_cast<uint16_t>(value), 2);
  }
  return file;
}

}  // namespace

void RegisterSoundTypes(TypeRegistry& types) {
  types.Enum<Waveform>("Waveform")
      .Value("sine", Waveform::kSine)
      .Value("triangle", Waveform::kTriangle)
      .Value("square", Waveform::kSquare)
      .Value("sawtooth", Waveform::kSawtooth)
      .Value("noise", Waveform::kNoise);
  types.Struct<Tone>("Tone")
      .Doc("A tone that starts at some time within a sound.")
      .Field("wave", &Tone::wave)
      .Doc(
          "Sine and triangle are soft, square and sawtooth are sharp. Noise is "
          "for hits, steps and explosions.")
      .Field("start", &Tone::start)
      .Range(0, kMaxSeconds)
      .Unit("s")
      .Field("duration", &Tone::duration)
      .Range(0.001, kMaxSeconds)
      .Unit("s")
      .Field("frequency", &Tone::frequency)
      .Doc("For noise, lower is darker, and a hiss needs 10000.")
      .Range(10, 20000)
      .Unit("Hz")
      .Field("end_frequency", &Tone::end_frequency)
      .Doc("Where it glides to, such as up for a jump. Null to stay.")
      .Range(10, 20000)
      .Unit("Hz")
      .Field("note", &Tone::note)
      .Doc("Instead of the frequency, such as \"A4\", \"C#5\" or \"Bb3\".")
      .Field("volume", &Tone::volume)
      .Range(0, 1)
      .Field("fade", &Tone::fade)
      .Doc("0 keeps the volume, and 1 lets it fall to silence, like a bell.")
      .Range(0, 1)
      .Field("attack", &Tone::attack)
      .Doc("How long it takes to begin.")
      .Range(0, 10)
      .Unit("s")
      .Field("release", &Tone::release)
      .Doc("How long it takes to stop at its end. 0 clicks.")
      .Range(0, 10)
      .Unit("s");
  types.Struct<Sound>("Sound")
      .Doc("Tones that are mixed, and made quieter if they are too loud.")
      .Field("tones", &Sound::tones)
      .Field("length", &Sound::length)
      .Doc(
          "For music that repeats, the time after which it starts again. Null "
          "for the end of the last tone.")
      .Range(0.001, kMaxSeconds)
      .Unit("s");
}

StatusOr<float> NoteFrequency(std::string_view note) {
  const auto fail = [&] {
    return Invalid(std::format(
        "\"{}\" is not a note such as \"A4\", \"C#5\" or \"Bb3\"", note));
  };
  // Steps above C for A to G.
  constexpr int kSteps[] = {9, 11, 0, 2, 4, 5, 7};
  if (note.size() < 2 || note.size() > 3) return fail();
  if (note[0] < 'A' || note[0] > 'G') return fail();
  int step = kSteps[note[0] - 'A'];
  if (note.size() == 3) {
    if (note[1] != '#' && note[1] != 'b') return fail();
    step += note[1] == '#' ? 1 : -1;
  }
  if (note.back() < '0' || note.back() > '8') return fail();
  const int octave = note.back() - '0';
  const int from_a4 = step - 9 + 12 * (octave - 4);
  return static_cast<float>(440 * std::exp2(from_a4 / 12.0));
}

namespace {

Status CheckSound(const Sound& sound) {
  if (sound.tones.empty()) return Invalid("tones: there are none");
  if (sound.tones.size() > kMaxTones) {
    return Invalid(std::format("tones: at most {}", kMaxTones));
  }
  double total = 0;
  for (size_t i = 0; i < sound.tones.size(); ++i) {
    const Tone& tone = sound.tones[i];
    total += tone.duration;
    if (tone.note.empty()) continue;
    const Status status = NoteFrequency(tone.note).status();
    if (!status.ok()) {
      return Invalid(std::format("tones[{}].note: {}", i, status.message()));
    }
  }
  if (SecondsOf(sound) > kMaxSeconds) {
    return Invalid(
        std::format("the sound is longer than {} seconds", kMaxSeconds));
  }
  if (total > kMaxToneSeconds) {
    return Invalid(std::format("the tones take more than {} seconds together",
                               kMaxToneSeconds));
  }
  return OkStatus();
}

}  // namespace

StatusOr<std::string> RenderSound(const Sound& sound) {
  MO_RETURN_IF_ERROR(CheckSound(sound));
  std::vector<float> samples(static_cast<size_t>(
      std::max(1.0, std::round(SecondsOf(sound) * kSampleRate))));
  for (size_t i = 0; i < sound.tones.size(); ++i) {
    const Tone& tone = sound.tones[i];
    float from = tone.frequency;
    if (!tone.note.empty()) {
      MO_ASSIGN_OR_RETURN(from, NoteFrequency(tone.note));
    }
    AddTone(tone, from, tone.end_frequency.value_or(from),
            static_cast<uint32_t>(i), samples);
  }
  float loudest = 1;
  for (const float sample : samples) {
    loudest = std::max(loudest, std::abs(sample));
  }
  for (float& sample : samples) sample /= loudest;
  return EncodeWav(samples);
}

}  // namespace moengine
