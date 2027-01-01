#include "dialogs.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <chrono>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/project.h"

namespace moengine {
namespace {

constexpr std::string_view kSceneEnding = ".scene.json";

// People type "level", and mean scenes/level.scene.json.
std::string ScenePath(std::string text) {
  if (!text.ends_with(kSceneEnding)) text += kSceneEnding;
  if (text.find('/') == std::string::npos) text.insert(0, "scenes/");
  return text;
}

std::string TimeSince(std::chrono::sys_seconds time) {
  const auto passed = std::chrono::system_clock::now() - time;
  const auto text = [](int64_t count, const char* unit) {
    return std::format("{} {}{} ago", count, unit, count == 1 ? "" : "s");
  };
  const auto minutes = std::chrono::floor<std::chrono::minutes>(passed);
  const auto hours = std::chrono::floor<std::chrono::hours>(passed);
  if (minutes < std::chrono::minutes(1)) return "just now";
  if (hours < std::chrono::hours(1)) return text(minutes.count(), "minute");
  if (hours < std::chrono::hours(48)) return text(hours.count(), "hour");
  return text(std::chrono::floor<std::chrono::days>(passed).count(), "day");
}

float FieldWidth() { return 24 * ImGui::GetFontSize(); }

}  // namespace

void Dialogs::Show(Dialog dialog) {
  dialog_ = dialog;
  is_new_ = dialog != Dialog::kNone;
}

void Dialogs::WhenSaved(UiContext& context, Action action) {
  const EditorSession* const session = context.editor.session();
  discards_ = false;
  if (!session || !session->is_modified()) {
    action(context);
    return;
  }
  when_saved_ = std::move(action);
  Show(Dialog::kUnsaved);
}

void Dialogs::NewScene(UiContext& context) {
  WhenSaved(context, [this](UiContext&) {
    path_.clear();
    Show(Dialog::kNewScene);
  });
}

void Dialogs::OpenScene(UiContext& context) {
  WhenSaved(context, [this](const UiContext& now) {
    const Project* const project = now.editor.project();
    if (!project) return;
    StatusOr<std::vector<std::string>> scenes = project->ListScenes();
    no_scenes_ = scenes.ok() ? "The project has no scenes yet."
                             : std::string(scenes.status().message());
    scenes_ = scenes.ok() ? *std::move(scenes) : std::vector<std::string>();
    Show(Dialog::kOpenScene);
  });
}

void Dialogs::ChooseProject(UiContext& context) {
  WhenSaved(context, [this](UiContext&) { Show(Dialog::kStart); });
}

void Dialogs::OpenProject(UiContext& context, const std::string& directory) {
  WhenSaved(context,
            [this, directory = std::string(directory)](const UiContext& now) {
              now.commands.Post(
                  "project.open",
                  {{"directory", directory}, {"discard_changes", discards_}},
                  [this](const Json&) { Show(Dialog::kNone); });
            });
}

void Dialogs::Export(UiContext& context) {
  if (!context.editor.session()) return;
  when_saved_ = nullptr;
  export_.Begin(context);
  Show(Dialog::kExport);
}

void Dialogs::Close(UiContext& context) {
  WhenSaved(context, [this](UiContext&) { should_close_ = true; });
}

void Dialogs::Save(UiContext& context, const std::string& path,
                   bool overwrite) {
  context.commands.Post(
      "scene.save", {{"path", path}, {"overwrite", overwrite}},
      [this, &commands = context.commands, &editor = context.editor,
       &selection = context.selection](const Json&) {
        Show(Dialog::kNone);
        const Action next = std::exchange(when_saved_, nullptr);
        if (!next) return;
        UiContext now = {
            .editor = editor, .commands = commands, .selection = selection};
        next(now);
      });
}

void Dialogs::SaveScene(UiContext& context) {
  const EditorSession* const session = context.editor.session();
  if (!session) return;
  if (session->scene_path().empty()) {
    SaveSceneAs(context);
    return;
  }
  when_saved_ = nullptr;
  Save(context, "", /*overwrite=*/false);
}

void Dialogs::SaveSceneAs(UiContext& context) {
  if (!context.editor.session()) return;
  when_saved_ = nullptr;
  AskForPath(context);
}

void Dialogs::AskForPath(const UiContext& context) {
  path_ = context.editor.session()->scene_path();
  overwrites_ = false;
  Show(Dialog::kSaveAs);
}

void Dialogs::Draw(UiContext& context) {
  if (!context.editor.project() && dialog_ != Dialog::kStart) {
    Show(Dialog::kStart);
  }
  if (dialog_ == Dialog::kNone) AskForRecovery(context);
  if (dialog_ == Dialog::kNone) return;
  const char* const title = dialog_ == Dialog::kUnsaved     ? "Unsaved changes"
                            : dialog_ == Dialog::kRecovery  ? "Recovery"
                            : dialog_ == Dialog::kNewScene  ? "New scene"
                            : dialog_ == Dialog::kOpenScene ? "Open scene"
                            : dialog_ == Dialog::kSaveAs    ? "Save scene as"
                            : dialog_ == Dialog::kExport    ? "Export game"
                                                            : "Project";
  const bool was_new = std::exchange(is_new_, false);
  if (was_new) {
    context.commands.ClearError();
    ImGui::OpenPopup(title);
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),
                          ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(title, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  switch (dialog_) {
    case Dialog::kNone:
      break;
    case Dialog::kUnsaved:
      DrawUnsaved(context);
      break;
    case Dialog::kOpenScene:
      DrawOpenScene(context);
      break;
    case Dialog::kNewScene:
    case Dialog::kSaveAs:
      DrawPath(context, was_new);
      break;
    case Dialog::kStart:
      DrawStart(context);
      break;
    case Dialog::kExport:
      export_.Draw(context);
      ImGui::SameLine();
      DrawCancel("Close");
      break;
    case Dialog::kRecovery:
      DrawRecovery(context);
      break;
  }
  if (!context.commands.error().empty()) {
    // The menu, which shows it otherwise, is behind this.
    ImGui::PushTextWrapPos(FieldWidth());
    ImGui::TextUnformatted(context.commands.error().c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::EndPopup();
}

void Dialogs::DrawCancel(const char* label) {
  if (ImGui::Button(label) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    when_saved_ = nullptr;
    Show(Dialog::kNone);
  }
}

void Dialogs::DrawUnsaved(UiContext& context) {
  const EditorSession* const session = context.editor.session();
  const std::string path = session ? session->scene_path() : "";
  ImGui::Text("%s has changes that are not saved.",
              path.empty() ? "The new scene" : path.c_str());
  ImGui::Spacing();
  if (ImGui::Button("Save")) {
    if (path.empty()) {
      AskForPath(context);
    } else {
      Save(context, "", /*overwrite=*/false);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Do not save")) {
    discards_ = true;
    Show(Dialog::kNone);
    if (const Action next = std::exchange(when_saved_, nullptr)) next(context);
  }
  ImGui::SameLine();
  DrawCancel();
}

void Dialogs::DrawOpenScene(UiContext& context) {
  if (scenes_.empty()) {
    ImGui::TextDisabled("%s", no_scenes_.c_str());
  } else if (ImGui::BeginListBox(
                 "##scenes", ImVec2(FieldWidth(), 12 * ImGui::GetFontSize()))) {
    for (const std::string& scene : scenes_) {
      // Or the click would close the dialog, even if this fails.
      if (ImGui::Selectable(scene.c_str(), false,
                            ImGuiSelectableFlags_NoAutoClosePopups)) {
        context.commands.Post("scene.open",
                              {{"path", scene}, {"discard_changes", discards_}},
                              [this](const Json&) { Show(Dialog::kNone); });
      }
    }
    ImGui::EndListBox();
  }
  DrawCancel();
}

void Dialogs::DrawPath(UiContext& context, bool is_first) {
  const bool saves = dialog_ == Dialog::kSaveAs;
  if (is_first) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(FieldWidth());
  const bool entered =
      ImGui::InputTextWithHint("File", "scenes/level.scene.json", &path_,
                               ImGuiInputTextFlags_EnterReturnsTrue);
  if (saves) ImGui::Checkbox("Replace a file that exists", &overwrites_);
  ImGui::BeginDisabled(path_.empty());
  const bool is_done =
      ImGui::Button(saves ? "Save" : "Create") || (entered && !path_.empty());
  ImGui::EndDisabled();
  if (is_done && saves) {
    Save(context, ScenePath(path_), overwrites_);
  } else if (is_done) {
    context.commands.Post(
        "scene.create",
        {{"path", ScenePath(path_)}, {"discard_changes", discards_}},
        [this](const Json&) { Show(Dialog::kNone); });
  }
  ImGui::SameLine();
  DrawCancel();
}

void Dialogs::AskForRecovery(const UiContext& context) {
  const EditorSession* const session = context.editor.session();
  if (!session || session->files().root() == asked_for_) return;
  asked_for_ = session->files().root();
  StatusOr<std::vector<RecoveryCopy>> copies = session->ListRecoveryCopies();
  if (!copies.ok() || copies->empty()) return;
  copies_ = *std::move(copies);
  Show(Dialog::kRecovery);
}

void Dialogs::DrawRecovery(UiContext& context) {
  ImGui::TextUnformatted(
      "The editor ended before changes to these scenes were saved.");
  ImGui::Spacing();
  for (const RecoveryCopy& copy : copies_) {
    const std::string id = copy.id.ToString();
    ImGui::PushID(id.c_str());
    if (ImGui::Button("Restore")) {
      context.commands.Post("scene.restore", {{"copy", id}},
                            [this](const Json&) { Show(Dialog::kNone); });
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) {
      context.commands.Post("scene.delete_copy", {{"copy", id}},
                            [this, deleted = copy.id](const Json&) {
                              std::erase_if(copies_,
                                            [&](const RecoveryCopy& other) {
                                              return other.id == deleted;
                                            });
                              if (copies_.empty()) Show(Dialog::kNone);
                            });
    }
    ImGui::SameLine();
    ImGui::Text("%s, %s",
                copy.scene.empty() ? "A new scene" : copy.scene.c_str(),
                TimeSince(copy.time).c_str());
    ImGui::PopID();
  }
  ImGui::Separator();
  DrawCancel("Later");
}

void Dialogs::DrawStart(UiContext& context) {
  ImGui::TextDisabled("Drop the directory of a project here, or enter it.");
  ImGui::SetNextItemWidth(FieldWidth());
  ImGui::InputTextWithHint("Directory", "An absolute path",
                           &project_directory_);
  const auto done = [this](const Json&) { Show(Dialog::kNone); };
  ImGui::BeginDisabled(project_directory_.empty());
  if (ImGui::Button("Open project")) {
    context.commands.Post(
        "project.open",
        {{"directory", project_directory_}, {"discard_changes", discards_}},
        done);
  }
  ImGui::EndDisabled();
  ImGui::Separator();
  ImGui::SetNextItemWidth(FieldWidth());
  ImGui::InputTextWithHint("Name", "Of a new game", &project_name_);
  ImGui::BeginDisabled(project_directory_.empty() || project_name_.empty());
  if (ImGui::Button("Create project")) {
    context.commands.Post("project.create",
                          {{"directory", project_directory_},
                           {"name", project_name_},
                           {"discard_changes", discards_}},
                          done);
  }
  ImGui::EndDisabled();
  // There is nothing else to do without a project.
  if (context.editor.project()) {
    ImGui::Separator();
    DrawCancel();
  }
}

}  // namespace moengine
