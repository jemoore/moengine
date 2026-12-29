// Shows the cube in a window until it is closed.
//
// With --frames N, stops after N frames, resizing and minimizing the window on
// the way, and fails if anything went wrong. CI uses this to test presentation.

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "cube_scene.h"
#include "graphics_device.h"
#include "moengine/platform/input.h"
#include "moengine/renderer/renderer.h"
#include "test_gpu.h"

namespace moengine {
namespace {

// Polls events for up to 5 seconds, until the window is minimized or not.
bool WaitUntilMinimized(const Window& window, bool minimized) {
  for (int i = 0; i < 500 && window.IsMinimized() != minimized; ++i) {
    Window::PollEvents();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return window.IsMinimized() == minimized;
}

// Checks that there is nothing to draw to while minimized, and that there is
// again afterwards.
Status TestMinimizing(Window& window, GraphicsDevice& graphics,
                      CubeScene& scene) {
  window.Minimize();
  if (!WaitUntilMinimized(window, true)) {
    // Needs a window manager, which the virtual display in Linux CI lacks.
    std::cout << "Minimizing: not supported here\n";
    return OkStatus();
  }
  MO_ASSIGN_OR_RETURN(const nvrhi::IFramebuffer* const hidden,
                      graphics.BeginFrame());
  if (hidden) {
    return Status(StatusCode::kInternal, "got a frame while minimized");
  }
  window.Restore();
  if (!WaitUntilMinimized(window, false)) {
    return Status(StatusCode::kInternal, "the window was not restored");
  }
  for (int i = 0; i < 500; ++i) {
    Window::PollEvents();
    MO_ASSIGN_OR_RETURN(nvrhi::IFramebuffer* const target,
                        graphics.BeginFrame());
    if (target) {
      const nvrhi::CommandListHandle commands =
          graphics.nvrhi()->createCommandList();
      commands->open();
      scene.Draw(commands, target, 0);
      commands->close();
      graphics.nvrhi()->executeCommandList(commands);
      std::cout << "Minimizing: works\n";
      return graphics.EndFrame();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return Status(StatusCode::kInternal, "no frame after restoring the window");
}

// Presents frames of a scene with the real renderer.
Status TestRenderer() {
  Logger logger;
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  MO_ASSIGN_OR_RETURN(void* const vulkan,
                      GraphicsDevice::LoadVulkan(TestVulkanLibrary()));
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Window> window,
      Window::Create({.title = "moengine renderer",
                      .size = {640, 360},
                      .vulkan_get_instance_proc_addr = vulkan}));
  JobSystem jobs(2);
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Renderer> renderer,
      CreateTestRenderer(
          {.logger = &logger,
           .load_asset = [](const AssetId&) -> StatusOr<std::string> {
             return Status(StatusCode::kNotFound, "this test has no assets");
           },
           .jobs = &jobs,
           .window = window.get(),
           .enable_validation = true}));
  Input input;
  RenderScene scene;
  scene.objects = {{.mesh = AssetId::Random()}};  // Drawn as a cube.
  for (int frame = 0; frame < 60; ++frame) {
    Window::PollEvents();
    for (const InputEvent& event : window->TakeInput()) {
      MO_RETURN_IF_ERROR(input.Handle(event));
    }
    if (frame == 20) window->SetTitle("moengine input");
    if (frame == 30 || frame == 40) window->SetCursorLocked(frame == 30);
    if (frame == 10) {  // The first ones are without a camera.
      scene.camera =
          RenderCamera{.view_from_world = ComposeTrs({.position = {0, 0, -3}})};
    }
    if (frame % 20 == 19) window->Resize({400 + frame * 5, 300 + frame});
    MO_RETURN_IF_ERROR(renderer->Render(scene));
  }
  if (renderer->PassTimes().size() < 3) {
    return Status(StatusCode::kInternal, "the passes were not measured");
  }
  if (renderer->problem_count() > 0) {
    return Status(StatusCode::kInternal, "the renderer had problems");
  }
  std::cout << "Presented frames of a scene\n";
  return OkStatus();
}

Status Run(int frame_limit) {
  Logger logger;
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  MO_ASSIGN_OR_RETURN(void* const vulkan,
                      GraphicsDevice::LoadVulkan(TestVulkanLibrary()));
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Window> window,
      Window::Create({.title = "moengine cube",
                      .size = {960, 540},
                      .vulkan_get_instance_proc_addr = vulkan}));
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<GraphicsDevice> graphics,
                      CreateTestDevice({.logger = &logger,
                                        .window = window.get(),
                                        .enable_validation = true}));
  std::cout << "GPU: " << graphics->adapter_name() << "\n";
  nvrhi::IDevice* const device = graphics->nvrhi();
  {
    CubeScene scene(device);
    const nvrhi::CommandListHandle commands = device->createCommandList();
    const auto start = std::chrono::steady_clock::now();
    int frames = 0;
    while (!window->ShouldClose() &&
           (frame_limit == 0 || frames < frame_limit)) {
      const std::chrono::duration<float> time =
          std::chrono::steady_clock::now() - start;
      if (frame_limit > 0 && time.count() > 60) {
        return Status(StatusCode::kUnavailable, "presenting is too slow");
      }
      Window::PollEvents();
      MO_ASSIGN_OR_RETURN(nvrhi::IFramebuffer* const target,
                          graphics->BeginFrame());
      if (!target) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        continue;
      }
      commands->open();
      scene.Draw(commands, target, time.count());
      commands->close();
      device->executeCommandList(commands);
      MO_RETURN_IF_ERROR(graphics->EndFrame());
      ++frames;
      if (frame_limit > 0 && frames % 20 == 0) {
        window->Resize({400 + frames * 7 % 500, 300 + frames * 3 % 300});
      }
    }
    if (frame_limit > 0) {
      MO_RETURN_IF_ERROR(TestMinimizing(*window, *graphics, scene));
    }
    std::cout << "Presented " << frames << " frames\n";
    device->waitForIdle();
  }
  if (graphics->problem_count() > 0) {
    return Status(StatusCode::kInternal, "the graphics device had problems");
  }
  return OkStatus();
}

}  // namespace
}  // namespace moengine

// An exception would end the program, which is right for a test.
// NOLINTNEXTLINE(bugprone-exception-escape,misc-const-correctness)
int main(int argc, char** argv) {
  int frame_limit = 0;
  if (argc == 3 && std::string_view(argv[1]) == "--frames") {
    frame_limit = static_cast<int>(std::strtol(argv[2], nullptr, 10));
  }
  if (argc != 1 && frame_limit <= 0) {
    std::cerr << "Usage: " << argv[0] << " [--frames N]\n";
    return 2;
  }
  moengine::Status status = moengine::Run(frame_limit);
  if (status.ok() && frame_limit > 0) status = moengine::TestRenderer();
  if (!status.ok()) {
    std::cerr << status << "\n";
    return 1;
  }
  return 0;
}
