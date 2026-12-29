#include "audio_clip.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "moengine/audio/audio_info.h"

namespace moengine {
namespace {

constexpr uint64_t kShortFrames = uint64_t{10} * kSampleRate;
// A day. Files can claim any length.
constexpr uint64_t kMaxFrames = uint64_t{24} * 3600 * kSampleRate;
constexpr uint32_t kMaxChannels = 8;
constexpr uint32_t kMinRate = 4'000;
constexpr uint32_t kMaxRate = 384'000;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

StatusOr<AudioInfo> ReadHeader(std::string_view file) {
  const ma_decoder_config config = ma_decoder_config_init_default();
  ma_decoder decoder;
  if (ma_decoder_init_memory(file.data(), file.size(), &config, &decoder) !=
      MA_SUCCESS) {
    return Invalid("not a valid WAV, FLAC, MP3 or Ogg Vorbis file");
  }
  ma_uint32 channels = 0;
  ma_uint32 rate = 0;
  const ma_result result = ma_decoder_get_data_format(
      &decoder, nullptr, &channels, &rate, nullptr, 0);
  ma_decoder_uninit(&decoder);
  if (result != MA_SUCCESS || channels == 0 || channels > kMaxChannels) {
    return Invalid(std::format("must have 1 to {} channels", kMaxChannels));
  }
  if (rate < kMinRate || rate > kMaxRate) {
    return Invalid(std::format("the sample rate must be from {} to {} Hz",
                               kMinRate, kMaxRate));
  }
  return AudioInfo{.channels = static_cast<int>(channels),
                   .sample_rate = static_cast<int>(rate)};
}

}  // namespace

StatusOr<std::unique_ptr<AudioDecoder>> AudioDecoder::Open(
    std::string_view file) {
  MO_ASSIGN_OR_RETURN(const AudioInfo info, ReadHeader(file));
  // More channels are mixed down.
  const auto channels = static_cast<ma_uint32>(std::min(info.channels, 2));
  const ma_decoder_config config =
      ma_decoder_config_init(ma_format_f32, channels, kSampleRate);
  std::unique_ptr<AudioDecoder> result(new AudioDecoder());
  if (ma_decoder_init_memory(file.data(), file.size(), &config,
                             &result->decoder_) != MA_SUCCESS) {
    result->decoder_ = {};
    return Invalid("cannot be decoded");
  }
  ma_uint64 frames = 0;
  if (ma_decoder_get_length_in_pcm_frames(&result->decoder_, &frames) !=
          MA_SUCCESS ||
      frames == 0) {
    return Invalid("has no samples");
  }
  if (frames > kMaxFrames) return Invalid("is longer than a day");
  result->frames_ = frames;
  return result;
}

AudioDecoder::~AudioDecoder() {
  if (decoder_.pBackend) ma_decoder_uninit(&decoder_);
}

StatusOr<std::shared_ptr<AudioClip>> AudioClip::Open(std::string file) {
  std::shared_ptr<AudioClip> clip(new AudioClip());
  clip->file_ = std::move(file);
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<AudioDecoder> decoder,
                      AudioDecoder::Open(clip->file_));
  clip->channels_ = decoder->channels();
  clip->frames_ = decoder->frames();
  return clip;
}

bool AudioClip::is_short() const { return frames_ <= kShortFrames; }

std::shared_ptr<const AudioClip::Samples> AudioClip::samples() const {
  const std::scoped_lock lock(mutex_);
  return samples_;
}

void AudioClip::Decode() {
  const StatusOr<std::unique_ptr<AudioDecoder>> decoder =
      AudioDecoder::Open(file_);
  if (!decoder.ok()) return;  // It worked before, so this cannot happen.
  Samples samples(frames_ * channels_);
  ma_uint64 read = 0;
  ma_decoder_read_pcm_frames(&(*decoder)->decoder(), samples.data(), frames_,
                             &read);
  samples.resize(read * channels_);
  if (samples.empty()) return;
  auto shared = std::make_shared<const Samples>(std::move(samples));
  const std::scoped_lock lock(mutex_);
  samples_ = std::move(shared);
}

StatusOr<AudioInfo> CheckAudioFile(std::string_view file) {
  MO_ASSIGN_OR_RETURN(AudioInfo info, ReadHeader(file));
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<AudioDecoder> decoder,
                      AudioDecoder::Open(file));
  std::array<float, size_t{4096} * kOutputChannels> samples = {};
  uint64_t total = 0;
  while (true) {
    ma_uint64 read = 0;
    const ma_result result = ma_decoder_read_pcm_frames(
        &decoder->decoder(), samples.data(), 4096, &read);
    total += read;
    if (result == MA_AT_END || read == 0) break;
    if (result != MA_SUCCESS) return Invalid("has wrong samples");
  }
  // Conversion to another rate can swallow a few at the end.
  constexpr uint64_t kTolerance = 100;
  if (total + kTolerance < decoder->frames()) {
    return Invalid(
        std::format("ends after {:.2f} of {:.2f} seconds",
                    static_cast<double>(total) / kSampleRate,
                    static_cast<double>(decoder->frames()) / kSampleRate));
  }
  info.seconds = static_cast<double>(decoder->frames()) / kSampleRate;
  return info;
}

}  // namespace moengine
