// How long the parts of the running game take.

#ifndef MOENGINE_EDITOR_UI_SRC_PROFILER_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_PROFILER_PANEL_H_

#include <vector>

#include "moengine/renderer/renderer.h"
#include "ui_context.h"

namespace moengine {

// Only looks at the game, without commands: those would end a drag of the user
// and hide the last error.
class ProfilerPanel {
 public:
  void Draw(const UiContext& context);

 private:
  std::vector<PassTime> passes_;  // From a moment ago, to be readable.
  double read_time_ = -1;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_PROFILER_PANEL_H_
