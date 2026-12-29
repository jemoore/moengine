#include "audio_device.h"

#include <cstddef>
#include <utility>

#include "audio_clip.h"

namespace moengine {

StatusOr<std::unique_ptr<AudioDevice>> AudioDevice::Open(Fill fill) {
  std::unique_ptr<AudioDevice> result(new AudioDevice(std::move(fill)));
  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = kOutputChannels;
  config.sampleRate = kSampleRate;
  config.pUserData = result.get();
  config.dataCallback = [](ma_device* device, void* output,
                           const void* /*input*/, ma_uint32 frames) {
    static_cast<AudioDevice*>(device->pUserData)
        ->fill_(std::span(static_cast<float*>(output),
                          size_t{frames} * kOutputChannels));
  };
  config.notificationCallback = [](const ma_device_notification* event) {
    if (event->type == ma_device_notification_type_stopped) {
      static_cast<AudioDevice*>(event->pDevice->pUserData)->lost_ = true;
    }
  };
  ma_result status = ma_device_init(nullptr, &config, &result->device_);
  if (status == MA_SUCCESS) {
    result->initialized_ = true;
    status = ma_device_start(&result->device_);
  }
  if (status != MA_SUCCESS) {
    return Status(StatusCode::kUnavailable, ma_result_description(status));
  }
  return result;
}

AudioDevice::~AudioDevice() {
  if (initialized_) ma_device_uninit(&device_);
}

std::string AudioDevice::name() const { return device_.playback.name; }

}  // namespace moengine
