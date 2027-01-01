#include "moengine/editor_ui/editor_ui.h"

#include <imgui.h>
#include <imgui_internal.h>  // For the first layout.

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include "editor_ui_parts.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/project.h"
#include "ui_commands.h"
#include "ui_context.h"

namespace moengine {
namespace {

// Where the panels are until the user moves them.
void DockPanels(ImGuiID space) {
  if (ImGui::DockBuilderGetNode(space)) return;
  ImGui::DockBuilderAddNode(space, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(space, ImGui::GetMainViewport()->WorkSize);
  ImGuiID middle = space;
  const ImGuiID bottom = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down,
                                                     0.3f, nullptr, &middle);
  const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right,
                                                    0.3f, nullptr, &middle);
  const ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.25f,
                                                   nullptr, &middle);
  ImGui::DockBuilderDockWindow("Hierarchy", left);
  ImGui::DockBuilderDockWindow("Scene", middle);
  ImGui::DockBuilderDockWindow("Game", middle);
  ImGui::DockBuilderDockWindow("Source", middle);
  ImGui::DockBuilderDockWindow("Inspector", right);
  ImGui::DockBuilderDockWindow("Assets", bottom);
  ImGui::DockBuilderDockWindow("Console", bottom);
  ImGui::DockBuilderDockWindow("Profiler", bottom);
  ImGui::DockBuilderFinish(space);
}

}  // namespace

void EditorUi::Parts::StartOrStop() {
  if (editor.play() && editor.play()->game()) {
    commands.Post("play.stop", Json::object());
    return;
  }
  commands.Post("play.start", {{"real_time", true}});
}

void EditorUi::Parts::PauseOrResume() {
  const PlayMode* const play = editor.play();
  if (!play || !play->game()) return;
  commands.Post("play.set_real_time", {{"real_time", !play->is_real_time()}});
}

void EditorUi::Parts::DrawPlayButtons() {
  const PlayMode* const play = editor.play();
  const bool is_running = play && play->game();
  const bool can_go_on = is_running && !play->game()->has_quit();
  ImGui::Separator();
  if (ImGui::MenuItem(is_running ? "Stop" : "Play", "Ctrl+P", false, play)) {
    StartOrStop();
  }
  if (ImGui::MenuItem(can_go_on && !play->is_real_time() ? "Resume" : "Pause",
                      nullptr, false, can_go_on)) {
    PauseOrResume();
  }
  if (ImGui::MenuItem("Step", nullptr, false,
                      can_go_on && !play->is_real_time())) {
    commands.Post("play.step", {{"frames", 1}});
  }
  ImGui::Separator();
}

void EditorUi::Parts::DrawMenu(UiContext& context) {
  if (!ImGui::BeginMainMenuBar()) return;
  const EditorSession* const session = editor.session();
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New scene", "Ctrl+N", false, session)) {
      dialogs.NewScene(context);
    }
    if (ImGui::MenuItem("Open scene", "Ctrl+O", false, session)) {
      dialogs.OpenScene(context);
    }
    if (ImGui::MenuItem("Save", "Ctrl+S", false, session)) {
      dialogs.SaveScene(context);
    }
    if (ImGui::MenuItem("Save as", "Ctrl+Shift+S", false, session)) {
      dialogs.SaveSceneAs(context);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Export game", nullptr, false, session)) {
      dialogs.Export(context);
    }
    if (ImGui::MenuItem("Open project")) dialogs.ChooseProject(context);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false,
                        session && !session->undo_steps().empty())) {
      Undo();
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false,
                        session && !session->redo_steps().empty())) {
      Redo();
    }
    ImGui::Separator();
    const bool has_selection = !selection.ids().empty();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has_selection)) {
      DuplicateSelected(context);
    }
    if (ImGui::MenuItem("Delete", "Delete", false, has_selection)) {
      DeleteSelected(context);
    }
    ImGui::EndMenu();
  }
  DrawPlayButtons();
  if (session) {
    const std::string& path = session->scene_path();
    ImGui::TextDisabled("%s%s", path.empty() ? "New scene" : path.c_str(),
                        session->is_modified() ? " *" : "");
  }
  if (!commands.error().empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.4f, 1));
    if (ImGui::MenuItem(commands.error().c_str())) commands.ClearError();
    ImGui::PopStyleColor();
  }
  ImGui::EndMainMenuBar();
}

void EditorUi::Parts::HandleShortcuts(UiContext& context) {
  // Text fields have their own meaning of these. ImGui takes Cmd for Ctrl on a
  // Mac.
  if (!editor.session() || dialogs.is_open() || ImGui::GetIO().WantTextInput ||
      viewport.is_dragging() || viewport.is_flying()) {
    return;
  }
  const auto pressed = [](ImGuiKeyChord keys) {
    return ImGui::IsKeyChordPressed(keys);
  };
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_Z)) Undo();
  if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z) ||
      pressed(ImGuiMod_Ctrl | ImGuiKey_Y)) {
    Redo();
  }
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_N)) dialogs.NewScene(context);
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_O)) dialogs.OpenScene(context);
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_S)) dialogs.SaveScene(context);
  if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) {
    dialogs.SaveSceneAs(context);
  }
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_P)) StartOrStop();
  if (pressed(ImGuiMod_Ctrl | ImGuiKey_D)) DuplicateSelected(context);
  if (pressed(ImGuiKey_Delete) || pressed(ImGuiKey_Backspace)) {
    DeleteSelected(context);
  }
}

EditorUi::EditorUi(Options options)
    : parts_(std::make_unique<Parts>(std::move(options))) {}
EditorUi::~EditorUi() = default;

void EditorUi::Handle(const InputEvent& event) {
  if (parts_->game.Handle(event)) parts_->host.Handle(event);
}

Canvas EditorUi::Draw(const Frame& frame) {
  Parts& parts = *parts_;
  UiContext context = {.editor = parts.editor,
                       .commands = parts.commands,
                       .selection = parts.selection};
  if (const EditorSession* const session = parts.editor.session()) {
    parts.selection.Prune(session->scene());
  } else {
    parts.selection.Clear();
  }
  parts.host.BeginFrame(frame.size, frame.scale, frame.seconds);
  parts.DrawMenu(context);
  const ImGuiID space = ImGui::GetID("panels");
  DockPanels(space);
  ImGui::DockSpaceOverViewport(space);
  parts.hierarchy.Draw(context);
  parts.viewport.Draw(context, parts.host);
  parts.game.Draw(context, parts.host);
  parts.inspector.Draw(context);
  parts.source.Draw(context);
  parts.assets.Draw(context, parts.host);
  parts.profiler.Draw(context);
  parts.console.Draw(context,
                     parts.source);  // The last one is in front at first.
  parts.HandleShortcuts(context);
  for (const DroppedPath& dropped : std::exchange(parts.dropped, {})) {
    if (dropped.is_directory) {
      parts.dialogs.OpenProject(context, dropped.path);
    } else {
      AssetPanel::Import(context, dropped.path);
    }
  }
  // The user may have changed files in another program.
  if (frame.is_focused && !parts.was_focused && parts.editor.project()) {
    parts.commands.Post("asset.list", {{"limit", 1}});
  }
  parts.was_focused = frame.is_focused;
  if (std::exchange(parts.wants_to_close, false)) parts.dialogs.Close(context);
  parts.dialogs.Draw(context);
  const bool is_editing =
      ImGui::IsAnyItemActive() || parts.viewport.is_dragging();
  Canvas canvas = parts.host.EndFrame();
  parts.commands.RunPosted();
  // The drag or the text is finished, so the next one is another step.
  if (!is_editing) parts.commands.EndLive();
  return canvas;
}

void EditorUi::Drop(const std::filesystem::path& path) {
  std::error_code error;
  parts_->dropped.push_back(
      {.path = Utf8FromPath(path),
       .is_directory = std::filesystem::is_directory(path, error)});
}

void EditorUi::RequestClose() { parts_->wants_to_close = true; }

bool EditorUi::should_close() const { return parts_->dialogs.should_close(); }

bool EditorUi::locks_cursor() const { return parts_->game.locks_cursor(); }

CursorShape EditorUi::cursor() const { return parts_->host.cursor(); }

}  // namespace moengine
