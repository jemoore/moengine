// Opening, saving and exporting scenes and projects, and the question what to
// do with changes that would be lost.

#ifndef MOENGINE_EDITOR_UI_SRC_DIALOGS_H_
#define MOENGINE_EDITOR_UI_SRC_DIALOGS_H_

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "export_form.h"
#include "moengine/editor/recovery.h"
#include "ui_context.h"

namespace moengine {

class Dialogs {
 public:
  // These open a dialog, if the user has to decide something.
  void NewScene(UiContext& context);
  void OpenScene(UiContext& context);
  void SaveScene(UiContext& context);
  void SaveSceneAs(UiContext& context);
  // `directory` is absolute and has a project.json.
  void OpenProject(UiContext& context, const std::string& directory);
  // Shows the start screen.
  void ChooseProject(UiContext& context);
  // Afterwards, `should_close` is true, unless the user cancels.
  void Close(UiContext& context);
  void Export(UiContext& context);
  bool should_close() const { return should_close_; }
  bool is_open() const { return dialog_ != Dialog::kNone; }

  // The dialog that is open, and the start screen if there is no project.
  void Draw(UiContext& context);

 private:
  enum class Dialog {
    kNone,
    kUnsaved,
    kNewScene,
    kOpenScene,
    kSaveAs,
    kStart,
    kExport,
    kRecovery
  };
  using Action = std::function<void(UiContext&)>;

  void Show(Dialog dialog);
  // Runs `action` when no changes can be lost any more.
  void WhenSaved(UiContext& context, Action action);
  void Save(UiContext& context, const std::string& path, bool overwrite);
  // Then saves, and does what waits for that.
  void AskForPath(const UiContext& context);

  void DrawCancel(const char* label = "Cancel");
  void DrawUnsaved(UiContext& context);
  void DrawOpenScene(UiContext& context);
  void DrawPath(UiContext& context, bool is_first);
  void DrawStart(UiContext& context);
  void DrawRecovery(UiContext& context);
  // Once for each project.
  void AskForRecovery(const UiContext& context);

  Dialog dialog_ = Dialog::kNone;
  bool is_new_ = false;  // Whether it was not drawn yet.
  Action when_saved_;    // Nothing if saving is all.
  // Whether the user has said so. Otherwise, what someone else changes while a
  // dialog is open is kept.
  bool discards_ = false;
  bool should_close_ = false;

  std::string path_;
  bool overwrites_ = false;
  std::vector<std::string> scenes_;
  std::string no_scenes_;  // Why there are none.
  std::string project_directory_;
  std::string project_name_;
  ExportForm export_;
  std::filesystem::path asked_for_;  // The project of the last question.
  std::vector<RecoveryCopy> copies_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_DIALOGS_H_
