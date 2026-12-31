// The log.

#ifndef MOENGINE_EDITOR_UI_SRC_CONSOLE_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_CONSOLE_PANEL_H_

#include <cstdint>
#include <deque>
#include <string>

#include "moengine/core/log.h"
#include "moengine/editor/log_history.h"
#include "source_panel.h"
#include "ui_context.h"

namespace moengine {

class ConsolePanel {
 public:
  // `log` must outlive this.
  explicit ConsolePanel(const LogHistory& log) : log_(log) {}

  // Shows scripts in `source` when the user clicks on an error in them.
  void Draw(const UiContext& context, SourcePanel& source);

 private:
  static constexpr size_t kMaxLines = 10'000;

  struct Line {
    LogLevel level = LogLevel::kInfo;
    std::string text;
  };

  void ReadNew();

  const LogHistory& log_;
  uint32_t last_ = 0;  // The number of the last entry that was read.
  std::deque<Line> lines_;
  int min_level_ = static_cast<int>(LogLevel::kInfo);
  std::string search_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_CONSOLE_PANEL_H_
