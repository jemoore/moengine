#include <gtest/gtest.h>

#include <cstring>
#include <memory>

#include "cube_scene.h"
#include "graphics_device.h"
#include "image.h"
#include "test_gpu.h"

namespace moengine {
namespace {

TEST(CubeTest, MatchesGolden) {
  constexpr int kSize = 512;
  Logger logger;
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  StatusOr<std::unique_ptr<GraphicsDevice>> graphics =
      CreateTestDevice({.logger = &logger, .enable_validation = true});
  MO_SKIP_WITHOUT_GPU(graphics.status());
  nvrhi::IDevice* const device = (*graphics)->nvrhi();

  Image image{.width = kSize, .height = kSize, .pixels = {}};
  image.pixels.resize(size_t{kSize} * kSize);
  {
    const auto desc =
        nvrhi::TextureDesc()
            .setWidth(kSize)
            .setHeight(kSize)
            .setFormat(nvrhi::Format::SRGBA8_UNORM)
            .setIsRenderTarget(true)
            .enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    const nvrhi::TextureHandle target = device->createTexture(desc);
    const nvrhi::StagingTextureHandle staging =
        device->createStagingTexture(desc, nvrhi::CpuAccessMode::Read);
    CubeScene scene(device);
    const nvrhi::CommandListHandle commands = device->createCommandList();
    commands->open();
    scene.Draw(commands,
               device->createFramebuffer(
                   nvrhi::FramebufferDesc().addColorAttachment(target)),
               0.6f);
    commands->copyTexture(staging, {}, target, {});
    commands->close();
    device->executeCommandList(commands);
    device->waitForIdle();

    size_t pitch = 0;
    const void* const data = device->mapStagingTexture(
        staging, {}, nvrhi::CpuAccessMode::Read, &pitch);
    ASSERT_NE(data, nullptr);
    for (size_t y = 0; y < kSize; ++y) {
      std::memcpy(&image.pixels[y * kSize],
                  static_cast<const std::byte*>(data) + y * pitch,
                  kSize * sizeof(Image::Pixel));
    }
    device->unmapStagingTexture(staging);
  }
  EXPECT_EQ((*graphics)->problem_count(), 0);
  ExpectMatchesGolden(image, "cube");
}

}  // namespace
}  // namespace moengine
