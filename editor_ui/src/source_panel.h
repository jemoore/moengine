// Shows a script, at the line of an error.

#ifndef MOENGINE_EDITOR_UI_SRC_SOURCE_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_SOURCE_PANEL_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/asset_pipeline.h"
#include "ui_context.h"

namespace moengine {

struct SourceLocation {
  std::string path;  // Below assets/, such as "scripts/door.lua".
  int line = 1;
};

// The first place in a script of the project that `message` mentions, such as
// "scripts/door.lua:12: ...".
std::optional<SourceLocation> FindLocation(const AssetPipeline& assets,
                                           std::string_view message);

// Only for reading. Opening files in other programs is not safe: a system may
// run a script instead of showing it.
class SourcePanel {
 public:
  void Show(SourceLocation location);
  void Draw(const UiContext& context);

  bool is_open() const { return is_open_; }
  const SourceLocation& location() const { return location_; }

 private:
  void Read(const Project& project);

  bool is_open_ = false;
  SourceLocation location_;
  bool scrolls_ = false;  // To the line, in the next frame.
  std::vector<std::string> lines_;
  double read_time_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_SOURCE_PANEL_H_
