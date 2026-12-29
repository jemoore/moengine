// The connection to the sound card.

#ifndef MOENGINE_AUDIO_SRC_AUDIO_DEVICE_H_
#define MOENGINE_AUDIO_SRC_AUDIO_DEVICE_H_

#include <atomic>
#include <functional>
#include <memory>
#include <span>
#include <string>

#include "miniaudio.h"
#include "moengine/core/status.h"

namespace moengine {

class AudioDevice {
 public:
  // Fills a buffer with samples, on a thread of the device.
  using Fill = std::function<void(std::span<float>)>;

  // Opens the default device and starts it. Can take a while.
  static StatusOr<std::unique_ptr<AudioDevice>> Open(Fill fill);
  // Waits until `fill` no longer runs.
  ~AudioDevice();
  AudioDevice(const AudioDevice&) = delete;
  AudioDevice& operator=(const AudioDevice&) = delete;

  // Whether it has stopped, because it was unplugged for example.
  bool is_lost() const { return lost_; }
  std::string name() const;

 private:
  explicit AudioDevice(Fill fill) : fill_(std::move(fill)) {}

  const Fill fill_;
  std::atomic<bool> lost_ = false;
  bool initialized_ = false;
  ma_device device_;  // Only valid if `initialized_`.
};

}  // namespace moengine

#endif  // MOENGINE_AUDIO_SRC_AUDIO_DEVICE_H_
