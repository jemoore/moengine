#include "test_gpu.h"

#include <cstdlib>
#include <utility>

#ifdef __linux__
#include <dlfcn.h>
#endif

namespace moengine {
namespace {

// Vulkan unloads the driver along with the last instance. Memory that only the
// driver's globals point to would then look leaked to LeakSanitizer.
void KeepDriverLoaded() {
#ifdef __linux__
  // Mesa's software driver, used in CI. Does nothing if another one is in use.
  dlopen("libvulkan_lvp.so", RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE);
#endif
}

}  // namespace

std::string TestVulkanLibrary() {
#ifdef MOENGINE_VULKAN_LIBRARY
  return MOENGINE_VULKAN_LIBRARY;
#else
  return "";
#endif
}

bool IsGpuRequired() {
  const char* const value = std::getenv("MOENGINE_REQUIRE_GPU");
  return value && *value;
}

StatusOr<std::unique_ptr<GraphicsDevice>> CreateTestDevice(
    GraphicsDevice::Options options) {
  options.vulkan_library = TestVulkanLibrary();
  StatusOr<std::unique_ptr<GraphicsDevice>> device =
      GraphicsDevice::Create(options);
  if (device.ok()) KeepDriverLoaded();
  return device;
}

StatusOr<std::unique_ptr<Renderer>> CreateTestRenderer(
    Renderer::Options options) {
  options.vulkan_library = TestVulkanLibrary();
  StatusOr<std::unique_ptr<Renderer>> renderer =
      Renderer::Create(std::move(options));
  if (renderer.ok()) KeepDriverLoaded();
  return renderer;
}

}  // namespace moengine
