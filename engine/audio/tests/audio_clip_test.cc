#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <random>
#include <string>

#include "clips.h"
#include "fuzz.h"
#include "moengine/audio/audio_info.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"

namespace moengine {
namespace {

using testing::HasSubstr;

std::string ReadClip(const std::string& name) {
  const auto files = FileSystem::Open(MOENGINE_CLIPS_DIRECTORY);
  EXPECT_EQ(files.status(), OkStatus());
  return files->ReadFile(name).value();
}

TEST(CheckAudioFileTest, ReadsAllFormats) {
  for (const std::string name :
       {"tone.wav", "tone.flac", "tone.mp3", "tone.ogg"}) {
    const auto info = CheckAudioFile(ReadClip(name));
    ASSERT_EQ(info.status(), OkStatus()) << name;
    EXPECT_EQ(info->channels, name == "tone.ogg" ? 2 : 1) << name;
    EXPECT_EQ(info->sample_rate, 44'100) << name;
    // Lossy formats can only have blocks of a certain size.
    EXPECT_NEAR(info->seconds, 0.5, 0.06) << name;
  }
}

// The thread sanitizer finds decoders that share data.
TEST(CheckAudioFileTest, ReadsSeveralFilesAtTheSameTime) {
  JobSystem jobs(4);
  for (const std::string name :
       {"tone.wav", "tone.flac", "tone.mp3", "tone.ogg"}) {
    const std::string file = ReadClip(name);
    jobs.ParallelFor(32, 1, [&](size_t begin, size_t end) {
      for (size_t i = begin; i < end; ++i) {
        EXPECT_EQ(CheckAudioFile(file).status(), OkStatus()) << name;
      }
    });
  }
}

TEST(CheckAudioFileTest, MixesManyChannels) {
  const auto info = CheckAudioFile(MakeWav(0.1, Tone, 48'000, 6));
  ASSERT_EQ(info.status(), OkStatus());
  EXPECT_EQ(info->channels, 6);
  EXPECT_NEAR(info->seconds, 0.1, 1e-6);
}

TEST(CheckAudioFileTest, RefusesWhatIsNoSound) {
  for (const std::string& file :
       {std::string(), std::string("hello"), std::string(5000, 'x')}) {
    EXPECT_THAT(CheckAudioFile(file).status().message(),
                HasSubstr("not a valid"));
  }
  EXPECT_FALSE(CheckAudioFile(MakeWav(0, Tone)).ok());
  EXPECT_THAT(CheckAudioFile(MakeWav(1, Tone, 1'000)).status().message(),
              HasSubstr("sample rate"));
  EXPECT_FALSE(CheckAudioFile(MakeWav(0.01, Tone, 48'000, 9)).ok());
}

TEST(CheckAudioFileTest, SurvivesFilesThatAreCutOff) {
  for (const char* const name :
       {"tone.wav", "tone.flac", "tone.mp3", "tone.ogg"}) {
    const std::string file = ReadClip(name);
    for (size_t size = 0; size < file.size(); size += file.size() / 50) {
      (void)CheckAudioFile(file.substr(0, size));
    }
  }
  const std::string mp3 = ReadClip("tone.mp3");
  EXPECT_THAT(CheckAudioFile(mp3.substr(0, mp3.size() / 2)).status().message(),
              HasSubstr("ends after"));
}

TEST(CheckAudioFileTest, SurvivesDamagedFiles) {
  for (const char* const name :
       {"tone.wav", "tone.flac", "tone.mp3", "tone.ogg"}) {
    const std::string file = ReadClip(name);
    for (size_t i = 0; i < 200; ++i) {
      std::string damaged = file;
      // The start, where the headers are, and places all over the file.
      const size_t at = i < 100 ? i : i * 7919 % file.size();
      damaged[at] = static_cast<char>(damaged[at] ^ (i % 2 == 0 ? 0xff : 0x10));
      (void)CheckAudioFile(damaged);
    }
  }
}

// Otherwise a small file could need gigabytes and several seconds.
TEST(CheckAudioFileTest, IgnoresHowMuchTextAnOggFileClaims) {
  std::string file = ReadClip("tone.ogg");
  const size_t comments = file.find("\x03vorbis");
  ASSERT_NE(comments, std::string::npos);
  file.replace(comments + 7, 4, "\xfe\xff\xff\x7f");
  EXPECT_EQ(CheckAudioFile(file).status(), OkStatus());
}

TEST(CheckAudioFileTest, SurvivesRandomDamage) {
  std::mt19937 random(FuzzSeed(6));
  const int iterations = FuzzIterations(400);
  for (const char* const name :
       {"tone.wav", "tone.flac", "tone.mp3", "tone.ogg"}) {
    const std::string file = ReadClip(name);
    for (int i = 0; i < iterations / 4; ++i) {
      std::string damaged = file;
      for (size_t k = random() % 8 + 1; k > 0; --k) {
        // Half of them where the headers are.
        const size_t range = random() % 2 == 0
                                 ? file.size()
                                 : std::min<size_t>(file.size(), 200);
        damaged[random() % range] = static_cast<char>(random() % 256);
      }
      (void)CheckAudioFile(damaged);
    }
  }
}

}  // namespace
}  // namespace moengine
