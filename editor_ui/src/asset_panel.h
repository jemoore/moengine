// The assets of the project, and what is known about the selected one.

#ifndef MOENGINE_EDITOR_UI_SRC_ASSET_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_ASSET_PANEL_H_

#include <optional>
#include <string>

#include "imgui_host.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/made_files.h"
#include "ui_context.h"
#include "value_editor.h"

namespace moengine {

class AssetPanel {
 public:
  void Draw(UiContext& context, ImGuiHost& host);
  // Copies a file from outside into the directory for its kind.
  static void Import(UiContext& context, const std::string& file);

  const AssetId& selected() const { return selected_; }

 private:
  void DrawList(UiContext& context, ImGuiHost& host);
  void DrawDetails(UiContext& context, ImGuiHost& host);
  void DrawPreview(const Project& project, const AssetInfo& asset,
                   ImGuiHost& host);
  void DrawFile(UiContext& context, const AssetInfo& asset);
  void DrawFields(UiContext& context, const Project& project,
                  const AssetSource& source);
  // Makes a new file with a name that is free, and selects it.
  void Create(UiContext& context, const Project& project,
              const MadeFileKind& kind);
  // Runs a command with what the user has changed in the fields, if anything.
  // `kind` is null for the import settings of other files.
  void PostChanges(UiContext& context, const AssetId& source,
                   const MadeFileKind* kind);
  void Select(const AssetId& id);

  std::string search_;
  std::optional<AssetType> type_;  // Nothing for all.
  AssetId selected_;
  // Of the selected one.
  std::string path_;
  std::optional<Aabb> bounds_;  // Of a mesh, once it was read.
  // Those of a file made in the editor, or how the file is imported.
  Json fields_;
  Json edited_;
  double read_time_ = 0;
  ValueEditor values_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_ASSET_PANEL_H_
