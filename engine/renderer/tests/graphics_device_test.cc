#include "graphics_device.h"

#include <gtest/gtest.h>
#include <nvrhi/nvrhi.h>

#include <functional>
#include <memory>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using nvrhi::AllSubresources;
using nvrhi::Format;

class GraphicsDeviceTest : public testing::Test {
 protected:
  void SetUp() override {
    StatusOr<std::unique_ptr<GraphicsDevice>> device =
        CreateTestDevice({.logger = &logger_, .enable_validation = true});
    MO_SKIP_WITHOUT_GPU(device.status());
    device_ = *std::move(device);
  }
  void TearDown() override {
    if (device_) {
      EXPECT_EQ(device_->problem_count(), 0);
    }
  }

  nvrhi::TextureHandle Create(Format format, uint32_t samples) {
    const bool is_depth = format == Format::D32;
    return device_->nvrhi()->createTexture(
        nvrhi::TextureDesc()
            .setWidth(16)
            .setHeight(16)
            .setFormat(format)
            .setSampleCount(samples)
            .setDimension(samples > 1 ? nvrhi::TextureDimension::Texture2DMS
                                      : nvrhi::TextureDimension::Texture2D)
            .setIsRenderTarget(true)
            .setDebugName("Test")
            .enableAutomaticStateTracking(
                is_depth ? nvrhi::ResourceStates::DepthWrite
                         : nvrhi::ResourceStates::RenderTarget));
  }

  // Whether commands that use a texture keep it until the GPU has done them.
  bool IsKept(nvrhi::ITexture* texture,
              const std::function<void(nvrhi::ICommandList*)>& use) {
    const auto owners = [&] {
      texture->AddRef();
      return texture->Release();
    };
    nvrhi::IDevice* const device = device_->nvrhi();
    const auto before = owners();
    const nvrhi::CommandListHandle commands = device->createCommandList();
    commands->open();
    use(commands);
    commands->close();
    device->executeCommandList(commands);
    const bool is_kept = owners() > before;
    EXPECT_TRUE(device->waitForIdle());
    device->runGarbageCollection();
    EXPECT_EQ(owners(), before);
    return is_kept;
  }

  Logger logger_;
  std::unique_ptr<GraphicsDevice> device_;
};

// Otherwise, replacing an image that the GPU still works on, as when a window
// changes its size, ends in a lost device. See cmake/Dependencies.cmake.
TEST_F(GraphicsDeviceTest, KeepsTexturesThatCommandsUse) {
  const nvrhi::TextureHandle color = Create(Format::RGBA16_FLOAT, 1);
  const nvrhi::TextureHandle samples = Create(Format::RGBA16_FLOAT, 4);
  const nvrhi::TextureHandle depth = Create(Format::D32, 1);
  ASSERT_TRUE(color && samples && depth);

  EXPECT_TRUE(IsKept(color, [&](nvrhi::ICommandList* commands) {
    commands->clearTextureFloat(color, AllSubresources, nvrhi::Color(1));
  }));
  EXPECT_TRUE(IsKept(depth, [&](nvrhi::ICommandList* commands) {
    commands->clearDepthStencilTexture(depth, AllSubresources, true, 0, false,
                                       0);
  }));
  const auto resolve = [&](nvrhi::ICommandList* commands) {
    commands->resolveTexture(color, AllSubresources, samples, AllSubresources);
  };
  EXPECT_TRUE(IsKept(color, resolve));
  EXPECT_TRUE(IsKept(samples, resolve));
}

}  // namespace
}  // namespace moengine
