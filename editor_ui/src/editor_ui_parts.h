// What EditorUi is made of. Tests look inside.

#ifndef MOENGINE_EDITOR_UI_SRC_EDITOR_UI_PARTS_H_
#define MOENGINE_EDITOR_UI_SRC_EDITOR_UI_PARTS_H_

#include <string>
#include <utility>
#include <vector>

#include "asset_panel.h"
#include "console_panel.h"
#include "dialogs.h"
#include "game_panel.h"
#include "hierarchy_panel.h"
#include "imgui_host.h"
#include "inspector_panel.h"
#include "moengine/core/check.h"
#include "moengine/editor_ui/editor_ui.h"
#include "profiler_panel.h"
#include "source_panel.h"
#include "ui_commands.h"
#include "ui_context.h"
#include "viewport_panel.h"

namespace moengine {

struct DroppedPath {
  std::string path;
  bool is_directory = false;
};

struct EditorUi::Parts {
  explicit Parts(Options options)
      : editor(CheckedEditor(options)),
        commands(editor, std::move(options.run)),
        host({.get = std::move(options.get_clipboard),
              .set = std::move(options.set_clipboard)}),
        console(*options.log),
        game(std::move(options.send_input)),
        viewport(std::move(options.find_object)) {}

  static const Editor& CheckedEditor(const Options& options) {
    MO_CHECK(options.editor && options.log && options.run,
             "options are missing");
    return *options.editor;
  }

  void DrawMenu(UiContext& context);
  void DrawPlayButtons();
  void StartOrStop();
  void PauseOrResume();
  void HandleShortcuts(UiContext& context);
  void Undo() { commands.Post("edit.undo", Json::object()); }
  void Redo() { commands.Post("edit.redo", Json::object()); }

  const Editor& editor;
  UiCommands commands;
  Selection selection;
  std::vector<DroppedPath> dropped;  // Since the last frame.
  bool wants_to_close = false;
  bool was_focused = true;
  ImGuiHost host;
  HierarchyPanel hierarchy;
  InspectorPanel inspector;
  AssetPanel assets;
  ConsolePanel console;
  Dialogs dialogs;
  GamePanel game;
  ProfilerPanel profiler;
  SourcePanel source;
  ViewportPanel viewport;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_EDITOR_UI_PARTS_H_
