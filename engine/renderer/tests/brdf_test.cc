// Compares the shaders with a separate implementation, written from the
// published formulas and in another form.

#include "shaders/brdf_test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <glm/gtc/packing.hpp>
#include <memory>
#include <numbers>
#include <random>
#include <vector>

#include "brdf_table.h"
#include "graphics_device.h"
#include "moengine/core/math.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using std::numbers::pi;
using DVec3 = glm::dvec3;

// Smith's lambda for GGX.
double Lambda(double cosine, double alpha) {
  const double tan2 = 1 / (cosine * cosine) - 1;
  return (std::sqrt(1 + alpha * alpha * tan2) - 1) / 2;
}

// D * G / (4 * n_dot_v * n_dot_l), without Fresnel. +Z is the normal.
double ReferenceSpecular(const DVec3& light, const DVec3& view, double alpha) {
  const DVec3 half = glm::normalize(light + view);
  const double cos2 = half.z * half.z;
  const double tan2 = (1 - cos2) / cos2;
  const double a2 = alpha * alpha;
  const double distribution =
      1 / (pi * a2 * cos2 * cos2 * std::pow(1 + tan2 / a2, 2));
  const double shadowing =
      1 / (1 + Lambda(light.z, alpha) + Lambda(view.z, alpha));
  return distribution * shadowing / (4 * light.z * view.z);
}

double SchlickWeight(const DVec3& light, const DVec3& view) {
  return std::pow(1 - glm::dot(view, glm::normalize(light + view)), 5);
}

// What the table should hold, from adding up all directions of light.
glm::dvec2 ReferenceTable(double n_dot_v, double roughness) {
  constexpr int kSteps = 300;
  const DVec3 view(std::sqrt(1 - n_dot_v * n_dot_v), 0, n_dot_v);
  glm::dvec2 sum(0);
  for (int i = 0; i < kSteps; ++i) {
    const double theta = (i + 0.5) / kSteps * pi / 2;
    for (int j = 0; j < kSteps; ++j) {  // The other half is the same.
      const double phi = (j + 0.5) / kSteps * pi;
      const DVec3 light(std::sin(theta) * std::cos(phi),
                        std::sin(theta) * std::sin(phi), std::cos(theta));
      const double reflected =
          ReferenceSpecular(light, view, roughness * roughness) *
          std::cos(theta) * std::sin(theta);
      const double fresnel = SchlickWeight(light, view);
      sum += glm::dvec2(1 - fresnel, fresnel) * reflected;
    }
  }
  return sum * (2 * (pi / 2 / kSteps) * (pi / kSteps));
}

class BrdfTest : public testing::Test {
 protected:
  void SetUp() override {
    logger_.AddSink(std::make_shared<ConsoleLogSink>());
    StatusOr<std::unique_ptr<GraphicsDevice>> graphics =
        CreateTestDevice({.logger = &logger_, .enable_validation = true});
    MO_SKIP_WITHOUT_GPU(graphics.status());
    graphics_ = *std::move(graphics);
  }
  void TearDown() override {
    if (graphics_) {
      EXPECT_EQ(graphics_->problem_count(), 0);
    }
  }

  nvrhi::IDevice* device() { return graphics_->nvrhi(); }

 private:
  Logger logger_;
  std::unique_ptr<GraphicsDevice> graphics_;
};

TEST_F(BrdfTest, TableMatchesIntegration) {
  const nvrhi::CommandListHandle commands = device()->createCommandList();
  commands->open();
  const nvrhi::TextureHandle table = CreateBrdfTable(device(), commands);
  const nvrhi::StagingTextureHandle staging = device()->createStagingTexture(
      table->getDesc(), nvrhi::CpuAccessMode::Read);
  commands->copyTexture(staging, {}, table, {});
  commands->close();
  device()->executeCommandList(commands);
  device()->waitForIdle();
  size_t pitch = 0;
  const auto* const data =
      static_cast<const std::byte*>(device()->mapStagingTexture(
          staging, {}, nvrhi::CpuAccessMode::Read, &pitch));
  ASSERT_NE(data, nullptr);

  const auto at = [&](uint32_t x, uint32_t y) {
    uint32_t packed = 0;
    std::memcpy(&packed, data + y * pitch + x * sizeof(packed), sizeof(packed));
    return glm::unpackHalf2x16(packed);
  };
  // Smoother surfaces have highlights too small for the reference.
  for (const uint32_t y : {40u, 64u, 127u}) {
    for (const uint32_t x : {5u, 20u, 64u, 127u}) {
      // The reference would need many more steps here.
      if (x < 20 && y < 64) continue;
      const glm::dvec2 expected = ReferenceTable((x + 0.5) / kBrdfTableSize,
                                                 (y + 0.5) / kBrdfTableSize);
      EXPECT_NEAR(at(x, y).x, expected.x, 0.0015) << x << ", " << y;
      EXPECT_NEAR(at(x, y).y, expected.y, 0.0015) << x << ", " << y;
    }
  }
  for (uint32_t y = 0; y < kBrdfTableSize; ++y) {
    for (uint32_t x = 0; x < kBrdfTableSize; ++x) {
      // Nothing reflects more than it receives, or less than nothing.
      const Vec2 value = at(x, y);
      ASSERT_GE(std::min(value.x, value.y), 0) << x << ", " << y;
      ASSERT_LE(value.x + value.y, 1.002f) << x << ", " << y;
      // Smooth surfaces lose light only at flat angles.
      if (y < 12 && x >= 20) {
        ASSERT_GT(value.x + value.y, 0.99f) << x << ", " << y;
      }
    }
  }
  device()->unmapStagingTexture(staging);
}

TEST_F(BrdfTest, SpecularMatchesReference) {
  struct Input {
    Vec3 light;
    float alpha;
    Vec3 view;
    float f0;
  };
  static_assert(sizeof(Input) == 32);
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  std::uniform_real_distribution<float> unit(0, 1);
  const auto direction = [&] {
    const float z = glm::mix(0.02f, 1.0f, unit(random));
    const float phi = 2 * std::numbers::pi_v<float> * unit(random);
    const float radius = std::sqrt(1 - z * z);
    return Vec3(radius * std::cos(phi), radius * std::sin(phi), z);
  };
  std::vector<Input> inputs;
  for (int i = 0; i < 4'096; ++i) {
    const float roughness = glm::mix(0.045f, 1.0f, unit(random));
    inputs.push_back({.light = direction(),
                      .alpha = roughness * roughness,
                      .view = direction(),
                      .f0 = unit(random)});
  }

  const size_t input_size = inputs.size() * sizeof(Input);
  const size_t output_size = inputs.size() * sizeof(float);
  const nvrhi::BufferHandle input = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(input_size)
          .setStructStride(sizeof(Input))
          .enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource));
  const nvrhi::BufferHandle output =
      device()->createBuffer(nvrhi::BufferDesc()
                                 .setByteSize(output_size)
                                 .setStructStride(sizeof(float))
                                 .setCanHaveUAVs(true)
                                 .enableAutomaticStateTracking(
                                     nvrhi::ResourceStates::UnorderedAccess));
  const nvrhi::BufferHandle readback = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(output_size)
          .setCpuAccess(nvrhi::CpuAccessMode::Read)
          .enableAutomaticStateTracking(nvrhi::ResourceStates::CopyDest));
  const nvrhi::BindingLayoutHandle layout = device()->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::Compute)
          .addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0))
          .addItem(nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0)));
  const nvrhi::BindingSetHandle bindings = device()->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, input))
          .addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(0, output)),
      layout);
  const nvrhi::ShaderHandle shader = device()->createShader(
      nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Compute),
      shaders::kSpecularCs.data(), shaders::kSpecularCs.size_bytes());
  const nvrhi::ComputePipelineHandle pipeline = device()->createComputePipeline(
      nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(
          layout));
  const nvrhi::CommandListHandle commands = device()->createCommandList();
  commands->open();
  commands->writeBuffer(input, inputs.data(), input_size);
  commands->setComputeState(
      nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(bindings));
  commands->dispatch(static_cast<uint32_t>(inputs.size() / 64));
  commands->copyBuffer(readback, 0, output, 0, output_size);
  commands->close();
  device()->executeCommandList(commands);
  device()->waitForIdle();

  std::vector<float> results(inputs.size());
  const void* const data =
      device()->mapBuffer(readback, nvrhi::CpuAccessMode::Read);
  ASSERT_NE(data, nullptr);
  std::memcpy(results.data(), data, output_size);
  device()->unmapBuffer(readback);
  for (size_t i = 0; i < inputs.size(); ++i) {
    const DVec3 light = glm::normalize(DVec3(inputs[i].light));
    const DVec3 view = glm::normalize(DVec3(inputs[i].view));
    const double fresnel =
        glm::mix(double{inputs[i].f0}, 1.0, SchlickWeight(light, view));
    const double expected =
        ReferenceSpecular(light, view, inputs[i].alpha) * fresnel;
    // Sharp highlights amplify rounding errors.
    ASSERT_NEAR(results[i], expected, expected * 0.01 + 1e-5) << i;
  }
}

}  // namespace
}  // namespace moengine
