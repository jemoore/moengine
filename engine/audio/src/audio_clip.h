// A sound file in memory.

#ifndef MOENGINE_AUDIO_SRC_AUDIO_CLIP_H_
#define MOENGINE_AUDIO_SRC_AUDIO_CLIP_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "miniaudio.h"
#include "moengine/core/status.h"

namespace moengine {

// Everything is mixed at this rate.
inline constexpr uint32_t kSampleRate = 48'000;
inline constexpr uint32_t kOutputChannels = 2;

// Decodes a file to floating point at kSampleRate, with 1 or 2 channels.
class AudioDecoder {
 public:
  // `file` must outlive the decoder.
  static StatusOr<std::unique_ptr<AudioDecoder>> Open(std::string_view file);
  ~AudioDecoder();
  AudioDecoder(const AudioDecoder&) = delete;
  AudioDecoder& operator=(const AudioDecoder&) = delete;

  uint32_t channels() const { return decoder_.outputChannels; }
  uint64_t frames() const { return frames_; }  // As the file says.
  ma_decoder& decoder() { return decoder_; }

 private:
  AudioDecoder() = default;

  ma_decoder decoder_ = {};
  uint64_t frames_ = 0;
};

class AudioClip {
 public:
  using Samples = std::vector<float>;

  static StatusOr<std::shared_ptr<AudioClip>> Open(std::string file);

  const std::string& file() const { return file_; }
  uint32_t channels() const { return channels_; }
  double seconds() const { return static_cast<double>(frames_) / kSampleRate; }

  // Whether it is worth to keep the samples in memory.
  bool is_short() const;
  // Null until Decode is done. Both can be called on any thread.
  std::shared_ptr<const Samples> samples() const;
  void Decode();

 private:
  AudioClip() = default;

  std::string file_;
  uint32_t channels_ = 0;
  uint64_t frames_ = 0;
  mutable std::mutex mutex_;
  std::shared_ptr<const Samples> samples_;  // Guarded by mutex_.
};

}  // namespace moengine

#endif  // MOENGINE_AUDIO_SRC_AUDIO_CLIP_H_
