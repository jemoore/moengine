#include "editor_window.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "moengine/core/check.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/editor/mcp_endpoint.h"
#include "moengine/editor_ui/editor_ui.h"
#include "moengine/platform/input_types.h"
#include "moengine/platform/message_box.h"
#include "moengine/platform/window.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/canvas.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/renderer/renderer.h"

namespace moengine {

namespace {

Status RunWindow(const EditorWindowOptions& options) {
  Editor& editor = *options.editor;
  MO_ASSIGN_OR_RETURN(void* const vulkan,
                      Renderer::LoadVulkan(options.vulkan_library));
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Window> window,
      Window::Create({.title = "moengine",
                      .size = {1600, 960},
                      .vulkan_get_instance_proc_addr = vulkan}));
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Renderer> renderer,
      Renderer::Create(
          {.logger = options.logger,
           .load_asset =
               [&editor](const AssetId& id) { return editor.LoadAsset(id); },
           .jobs = options.jobs,
           .window = window.get(),
           .vulkan_library = options.vulkan_library}));
  editor.UseRenderer(*renderer);
  MO_RETURN_IF_ERROR(options.open_project());

  EditorUi ui(
      {.editor = &editor,
       .log = options.log,
       .run =
           [&](std::string_view command, const Json& parameters) {
             return editor.Run(command, parameters, "person");
           },
       .find_object =
           [&](const RenderScene& scene, uint32_t width, uint32_t height,
               uint32_t x, uint32_t y) {
             return renderer->FindObject(scene, width, height, x, y);
           },
       .send_input = [&](const InputEvent& event) { editor.SendInput(event); },
       .get_clipboard = [&] { return window->ClipboardText(); },
       .set_clipboard =
           [&](const std::string& text) { window->SetClipboardText(text); }});

  McpEndpoint agents(
      options.mcp_endpoint, editor.commands(),
      [&](std::string_view command, const Json& parameters,
          std::string_view author) {
        return editor.Run(command, parameters, author);
      },
      *options.logger);

  using Clock = std::chrono::steady_clock;
  Clock::time_point last = Clock::now();
  for (int frame = 0; !ui.should_close() &&
                      (options.frame_limit == 0 || frame < options.frame_limit);
       ++frame) {
    Window::PollEvents();
    for (const InputEvent& event : window->TakeInput()) ui.Handle(event);
    for (const std::filesystem::path& path : window->TakeDroppedFiles()) {
      ui.Drop(path);
    }
    if (window->ShouldClose()) {
      window->KeepOpen();
      window->Restore();  // It asks, which nobody would see otherwise.
      ui.RequestClose();
    }
    const Clock::time_point now = Clock::now();
    const Clock::duration delta = now - last;
    last = now;
    agents.Update(delta);
    editor.Update(delta);
    const WindowSize size = window->FramebufferSize();
    if (window->IsMinimized() || size.width <= 0 || size.height <= 0) {
      // Drawing waits for the display, but there is nothing to draw.
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    const Canvas canvas =
        ui.Draw({.size = Vec2(size.width, size.height),
                 .scale = window->ContentScale(),
                 .seconds = std::chrono::duration<float>(delta).count(),
                 .is_focused = window->IsFocused()});
    window->SetCursorLocked(ui.locks_cursor());
    window->SetCursorShape(ui.cursor());
    MO_RETURN_IF_ERROR(renderer->RenderCanvas(canvas));
  }
  if (options.frame_limit > 0 && renderer->problem_count() > 0) {
    return Status(StatusCode::kInternal, "the graphics driver has complained");
  }
  return OkStatus();
}

}  // namespace

Status RunEditorWindow(const EditorWindowOptions& options) {
  MO_CHECK(options.editor && options.log && options.logger && options.jobs &&
               options.open_project,
           "options are missing");
  const Status status = RunWindow(options);
  EditorSession* const session = options.editor->session();
  if (status.ok()) {
    // The user was asked, and does not want to keep what is left.
    if (session) session->DropRecoveryCopy();
    return status;
  }
  std::string text = "The editor has to close: " + status.ToString();
  if (session && session->is_modified()) {
    const Status saved = session->SaveRecoveryCopy();
    text += saved.ok()
                ? "\n\nYour changes are not lost. Open the project again "
                  "to restore them."
                : "\n\nYour changes could not be saved: " + saved.ToString();
  }
  // Tests have nobody who would close it.
  if (options.frame_limit == 0) ShowError("moengine", text);
  return status;
}

}  // namespace moengine
