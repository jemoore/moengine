#include "moengine/editor/sound.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "moengine/audio/audio_info.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/shape_importer.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::SizeIs;

constexpr int kRate = 48000;

std::vector<int> SamplesOf(const Sound& sound) {
  const StatusOr<std::string> wav = RenderSound(sound);
  EXPECT_EQ(wav.status(), OkStatus());
  std::vector<int> samples;
  if (!wav.ok()) return samples;
  samples.reserve(wav->size() / 2);
  for (size_t i = 44; i + 1 < wav->size(); i += 2) {
    samples.push_back(static_cast<int16_t>(
        static_cast<uint8_t>((*wav)[i]) |
        static_cast<unsigned>(static_cast<uint8_t>((*wav)[i + 1])) << 8U));
  }
  return samples;
}

int LoudestOf(std::span<const int> samples) {
  int loudest = 0;
  for (const int sample : samples) {
    loudest = std::max(loudest, std::abs(sample));
  }
  return loudest;
}

// How often it goes up through zero.
int WavesIn(std::span<const int> samples) {
  int waves = 0;
  for (size_t i = 1; i < samples.size(); ++i) {
    if (samples[i - 1] < 0 && samples[i] >= 0) ++waves;
  }
  return waves;
}

TEST(SoundTest, MakesFilesThatCanBePlayed) {
  const auto wav = RenderSound({.tones = {{.start = 0.5f, .duration = 0.25f}}});
  ASSERT_EQ(wav.status(), OkStatus());
  const auto info = CheckAudioFile(*wav);
  ASSERT_EQ(info.status(), OkStatus());
  EXPECT_EQ(info->channels, 1);
  EXPECT_EQ(info->sample_rate, kRate);
  EXPECT_NEAR(info->seconds, 0.75, 1e-4);
}

TEST(SoundTest, HasTheFrequencyOfEachWave) {
  for (const Waveform wave : {Waveform::kSine, Waveform::kTriangle,
                              Waveform::kSquare, Waveform::kSawtooth}) {
    const auto samples = SamplesOf({.tones = {{.wave = wave,
                                               .duration = 1,
                                               .frequency = 300,
                                               .volume = 0.5f,
                                               .fade = 0}}});
    EXPECT_NEAR(WavesIn(samples), 300, 1);
    EXPECT_NEAR(LoudestOf(samples), 16384, 1500);
  }
}

TEST(SoundTest, GlidesToAnotherFrequency) {
  const auto samples = SamplesOf({.tones = {{.wave = Waveform::kSine,
                                             .duration = 1,
                                             .frequency = 200,
                                             .end_frequency = 800.0f,
                                             .fade = 0}}});
  ASSERT_THAT(samples, SizeIs(kRate));
  const std::span all(samples);
  EXPECT_NEAR(WavesIn(all.first(4800)), 21, 2);
  EXPECT_NEAR(WavesIn(all.last(4800)), 75, 3);
}

TEST(SoundTest, FadesAndDoesNotClick) {
  const auto samples =
      SamplesOf({.tones = {{.duration = 1, .volume = 1, .attack = 0.1f}}});
  const std::span all(samples);
  EXPECT_LT(LoudestOf(all.first(10)), 200);
  EXPECT_LT(LoudestOf(all.last(10)), 200);
  EXPECT_NEAR(LoudestOf(all.subspan(24000, 1000)), 16384, 1000);
  const auto steady = SamplesOf({.tones = {{.duration = 1, .fade = 0}}});
  EXPECT_LT(LoudestOf(std::span(steady).last(10)), 200);
  EXPECT_NEAR(LoudestOf(std::span(steady).subspan(4800, 1000)),
              LoudestOf(std::span(steady).subspan(43000, 1000)), 100);
}

TEST(SoundTest, MakesNoise) {
  const Tone dark = {.wave = Waveform::kNoise, .duration = 1, .frequency = 200};
  Tone bright = dark;
  bright.frequency = 20000;
  const auto samples = SamplesOf({.tones = {dark}});
  EXPECT_GT(WavesIn(samples), 20);
  EXPECT_GT(WavesIn(SamplesOf({.tones = {bright}})), 10 * WavesIn(samples));
  EXPECT_EQ(samples, SamplesOf({.tones = {dark}}));
}

TEST(SoundTest, MixesTonesWithoutBecomingTooLoud) {
  const Tone tone = {
      .wave = Waveform::kSine, .duration = 0.1f, .volume = 1, .fade = 0};
  const auto one = SamplesOf({.tones = {tone}});
  const auto many = SamplesOf({.tones = std::vector<Tone>(20, tone)});
  ASSERT_EQ(many.size(), one.size());
  int difference = 0;
  for (size_t i = 0; i < one.size(); ++i) {
    difference = std::max(difference, std::abs(many[i] - one[i]));
  }
  EXPECT_LT(difference, 50);
}

TEST(SoundTest, CutsOrExtendsToTheLength) {
  EXPECT_THAT(SamplesOf({.tones = {{.duration = 1}}, .length = 0.5f}),
              SizeIs(kRate / 2));
  EXPECT_THAT(SamplesOf({.tones = {{.duration = 1}}, .length = 2.0f}),
              SizeIs(kRate * 2));
  // A tone that begins after the end is not heard.
  EXPECT_EQ(LoudestOf(SamplesOf({.tones = {{.start = 5}}, .length = 1.0f})), 0);
}

TEST(SoundTest, KnowsNotes) {
  EXPECT_NEAR(*NoteFrequency("A4"), 440, 0.01);
  EXPECT_NEAR(*NoteFrequency("C4"), 261.63, 0.01);
  EXPECT_NEAR(*NoteFrequency("C#5"), 554.37, 0.01);
  EXPECT_NEAR(*NoteFrequency("Db5"), 554.37, 0.01);
  EXPECT_NEAR(*NoteFrequency("B3"), 246.94, 0.01);
  EXPECT_NEAR(*NoteFrequency("C0"), 16.35, 0.01);
  for (const char* const wrong :
       {"", "A", "4", "H4", "a4", "A9", "A#", "A+4", "A44", "A#44"}) {
    EXPECT_FALSE(NoteFrequency(wrong).ok()) << wrong;
  }
  const auto samples =
      SamplesOf({.tones = {{.duration = 1, .note = "A3", .fade = 0}}});
  EXPECT_NEAR(WavesIn(samples), 220, 1);
}

TEST(SoundTest, RefusesWhatTakesTooLong) {
  const auto message = [](const Sound& sound) {
    return std::string(RenderSound(sound).status().message());
  };
  EXPECT_THAT(message({}), HasSubstr("there are none"));
  EXPECT_THAT(message({.tones = {{}, {.note = "X"}}}),
              HasSubstr("tones[1].note"));
  EXPECT_THAT(message({.tones = {{.start = 100, .duration = 100}}}),
              HasSubstr("longer"));
  EXPECT_THAT(message({.tones = std::vector<Tone>(20, {.duration = 100})}),
              HasSubstr("together"));
  EXPECT_THAT(message({.tones = std::vector<Tone>(10001)}),
              HasSubstr("at most"));
}

TEST(SoundImporterTest, ReportsMistakes) {
  const TempDir dir;
  const FileSystem files = *FileSystem::Open(dir.path());
  const auto import = [&](const std::string& source) {
    const Json settings = Json::object();
    ImportContext context(files, AssetId::Random(), "assets/a.sound.json",
                          source, settings);
    return SoundImporter().Import(context).status();
  };
  EXPECT_EQ(import(R"({"tones": [{"note": "C4"}]})"), OkStatus());
  EXPECT_THAT(import("{}").message(), HasSubstr("tones"));
  EXPECT_THAT(import(R"({"tones": [{"volume": 2}]})").message(),
              HasSubstr("volume"));
}

}  // namespace
}  // namespace moengine
