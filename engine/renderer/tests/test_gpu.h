// What every test that needs a GPU uses to get one.

#ifndef MOENGINE_RENDERER_TESTS_TEST_GPU_H_
#define MOENGINE_RENDERER_TESTS_TEST_GPU_H_

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "graphics_device.h"
#include "moengine/renderer/renderer.h"

namespace moengine {

// The Vulkan library to use: MoltenVK on macOS, the system's elsewhere.
std::string TestVulkanLibrary();

// Whether a missing GPU is a failure: if MOENGINE_REQUIRE_GPU is set and not
// empty, as in CI.
bool IsGpuRequired();

StatusOr<std::unique_ptr<GraphicsDevice>> CreateTestDevice(
    GraphicsDevice::Options options);
StatusOr<std::unique_ptr<Renderer>> CreateTestRenderer(
    Renderer::Options options);

}  // namespace moengine

// Skips the test if `status` reports that there is no GPU, or fails it if there
// has to be one.
#define MO_SKIP_WITHOUT_GPU(status)                                \
  if (const ::moengine::Status& mo_gpu = (status); !mo_gpu.ok()) { \
    ASSERT_FALSE(::moengine::IsGpuRequired()) << mo_gpu;           \
    GTEST_SKIP() << mo_gpu;                                        \
  }

#endif  // MOENGINE_RENDERER_TESTS_TEST_GPU_H_
