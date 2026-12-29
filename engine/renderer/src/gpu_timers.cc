#include "gpu_timers.h"

#include <algorithm>
#include <span>
#include <tuple>

namespace moengine {

void GpuTimers::BeginFrame() {
  Collect();
  const auto free = std::ranges::find(frames_, false, &Frame::is_pending);
  current_ = free == frames_.end() ? nullptr : &*free;
  if (current_) current_->count = 0;
}

void GpuTimers::Measure(nvrhi::ICommandList* commands, const char* name,
                        const std::function<void()>& pass) {
  nvrhi::ITimerQuery* query = nullptr;
  if (current_) {
    if (current_->count == current_->steps.size()) {
      current_->steps.push_back({.query = device_->createTimerQuery()});
    }
    Step& step = current_->steps[current_->count++];
    step.name = name;
    query = step.query;
  }
  commands->beginMarker(name);
  if (query) {
    device_->resetTimerQuery(query);
    commands->beginTimerQuery(query);
  }
  pass();
  if (query) commands->endTimerQuery(query);
  commands->endMarker();
}

void GpuTimers::EndFrame() {
  if (!current_) return;
  current_->is_pending = true;
  current_->number = ++frame_number_;
  current_ = nullptr;
}

void GpuTimers::Collect() {
  // From old to new, so that the newest stays.
  std::array<Frame*, std::tuple_size_v<decltype(frames_)>> order{};
  std::ranges::transform(frames_, order.begin(),
                         [](Frame& frame) { return &frame; });
  std::ranges::sort(order, {}, &Frame::number);
  for (Frame* const frame : order) {
    if (!frame->is_pending) continue;
    const auto steps = std::span(frame->steps).first(frame->count);
    const bool is_done = std::ranges::all_of(steps, [&](const Step& step) {
      return !step.query || device_->pollTimerQuery(step.query);
    });
    if (!is_done) return;
    times_.clear();
    for (const Step& step : steps) {
      if (!step.query) continue;
      times_.push_back(
          {.name = step.name,
           .milliseconds = device_->getTimerQueryTime(step.query) * 1000});
    }
    frame->is_pending = false;
  }
}

}  // namespace moengine
