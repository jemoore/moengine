// Measures how long the GPU works on each pass, without waiting for it.

#ifndef MOENGINE_RENDERER_SRC_GPU_TIMERS_H_
#define MOENGINE_RENDERER_SRC_GPU_TIMERS_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "moengine/renderer/renderer.h"

namespace moengine {

class GpuTimers {
 public:
  explicit GpuTimers(nvrhi::IDevice* device) : device_(device) {}

  // Call once before the passes of a frame.
  void BeginFrame();
  // Records what `pass` does as one named step. Steps must not be nested. If
  // steps do not depend on each other, the GPU may overlap them, and time is
  // counted for the wrong one. Measure them as one step.
  void Measure(nvrhi::ICommandList* commands, const char* name,
               const std::function<void()>& pass);
  // Call after the commands of the frame were submitted. Without this, the
  // frame is forgotten.
  void EndFrame();

  // Takes over what the GPU has finished.
  void Collect();
  // Of the last frame that the GPU has finished, in order.
  const std::vector<PassTime>& times() const { return times_; }

 private:
  struct Step {
    const char* name = nullptr;
    nvrhi::TimerQueryHandle query;
  };
  struct Frame {
    // Kept for reuse, so there can be more than `count`.
    std::vector<Step> steps;
    size_t count = 0;
    uint64_t number = 0;
    bool is_pending = false;  // Submitted, and not collected yet.
  };

  nvrhi::IDevice* const device_;
  // One more than the GPU can be behind. If all are pending, a frame is not
  // measured.
  std::array<Frame, 4> frames_;
  Frame* current_ = nullptr;
  uint64_t frame_number_ = 0;
  std::vector<PassTime> times_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_GPU_TIMERS_H_
