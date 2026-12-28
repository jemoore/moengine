// The go/no-go test for NVRHI (docs/design/07-implementation-plan.md, M1).
//
// The suites GraphicsWindowProbe, GraphicsSoakProbe and GraphicsLoadProbe need
// a display, a long time or a real GPU, so CTest leaves them out. Run them
// with tools/graphics_probe.py.

#include <gtest/gtest.h>
#include <nvrhi/utils.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <dlfcn.h>
#endif

#include "graphics_device.h"
#include "moengine/core/math.h"
#include "process_memory.h"
#include "shaders/probe.h"

namespace moengine {
namespace {

using nvrhi::BindingLayoutItem;
using nvrhi::BindingSetItem;
using nvrhi::Format;
using nvrhi::ResourceStates;

struct Push {
  Mat4 matrix = Mat4(1.0f);
  Vec4 a = Vec4(0.0f);
  Vec4 b = Vec4(0.0f);
};
static_assert(sizeof(Push) == 96);

std::string VulkanLibrary() {
#ifdef MOENGINE_VULKAN_LIBRARY
  return MOENGINE_VULKAN_LIBRARY;
#else
  return "";
#endif
}

// Vulkan unloads the driver along with the last instance. Memory that only the
// driver's globals point to would then look leaked to LeakSanitizer.
void KeepDriverLoaded() {
#ifdef __linux__
  // Mesa's software driver, used in CI. Does nothing if another one is in use.
  dlopen("libvulkan_lvp.so", RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE);
#endif
}

bool GpuRequired() {
  const char* const value = std::getenv("MOENGINE_REQUIRE_GPU");
  return value && *value;
}

// Skips without a GPU, unless MOENGINE_REQUIRE_GPU is set, as it is in CI.
#define MO_CREATE_DEVICE_OR_SKIP(options)                          \
  if (const Status status = CreateDevice(options); !status.ok()) { \
    ASSERT_FALSE(GpuRequired()) << status;                         \
    GTEST_SKIP() << status;                                        \
  }

class GraphicsProbe : public testing::Test {
 protected:
  void SetUp() override {
    MO_CREATE_DEVICE_OR_SKIP(DefaultOptions());
    std::cout << "GPU: " << graphics_->adapter_name() << "\n";
  }

  void TearDown() override {
    commands_ = nullptr;
    if (graphics_) {
      EXPECT_EQ(graphics_->problem_count(), 0);
      graphics_.reset();
    }
  }

  GraphicsDevice::Options DefaultOptions() {
    return {.logger = &logger_,
            .vulkan_library = VulkanLibrary(),
            .enable_validation = UseValidation()};
  }
  virtual bool UseValidation() const { return true; }

  Status CreateDevice(const GraphicsDevice::Options& options) {
    logger_.AddSink(std::make_shared<ConsoleLogSink>());
    MO_ASSIGN_OR_RETURN(graphics_, GraphicsDevice::Create(options));
    KeepDriverLoaded();
    commands_ = device()->createCommandList();
    return OkStatus();
  }

  GraphicsDevice& graphics() { return *graphics_; }
  nvrhi::IDevice* device() { return graphics_->nvrhi(); }
  nvrhi::ICommandList* commands() { return commands_; }

  void Submit() {
    commands_->close();
    device()->executeCommandList(commands_);
  }

  nvrhi::ShaderHandle Shader(nvrhi::ShaderType type,
                             std::span<const uint32_t> code,
                             const char* entry) {
    return device()->createShader(
        nvrhi::ShaderDesc().setShaderType(type).setEntryName(entry),
        code.data(), code.size_bytes());
  }
  nvrhi::ShaderHandle Vertex(std::span<const uint32_t> code) {
    return Shader(nvrhi::ShaderType::Vertex, code, "main");
  }
  nvrhi::ShaderHandle Pixel(std::span<const uint32_t> code) {
    return Shader(nvrhi::ShaderType::Pixel, code, "main");
  }

  // Layout and set for all stages. Push constants are always included.
  struct Bindings {
    nvrhi::BindingLayoutHandle layout;
    nvrhi::BindingSetHandle set;
  };
  Bindings Bind(std::vector<BindingSetItem> items) {
    items.push_back(BindingSetItem::PushConstants(0, sizeof(Push)));
    nvrhi::BindingSetDesc desc;
    for (const BindingSetItem& item : items) desc.addItem(item);
    Bindings result;
    EXPECT_TRUE(nvrhi::utils::CreateBindingSetAndLayout(
        device(), nvrhi::ShaderType::All, 0, desc, result.layout, result.set));
    return result;
  }

  nvrhi::TextureHandle Target(uint32_t size, Format format,
                              uint32_t samples = 1, uint32_t layers = 1) {
    const bool depth = format == Format::D32;
    return device()->createTexture(
        nvrhi::TextureDesc()
            .setWidth(size)
            .setHeight(size)
            .setArraySize(layers)
            .setSampleCount(samples)
            .setDimension(layers > 1 ? nvrhi::TextureDimension::Texture2DArray
                          : samples > 1 ? nvrhi::TextureDimension::Texture2DMS
                                        : nvrhi::TextureDimension::Texture2D)
            .setFormat(format)
            .setIsRenderTarget(true)
            .setIsTypeless(depth)
            .setInitialState(depth ? ResourceStates::DepthWrite
                                   : ResourceStates::RenderTarget)
            .setKeepInitialState(true)
            .setDebugName("Probe target"));
  }

  struct DrawOptions {
    nvrhi::ShaderHandle vertex;
    nvrhi::ShaderHandle pixel;
    Bindings bindings;
    nvrhi::FramebufferHandle framebuffer;
    Push push;
    uint32_t vertices = 3;  // 3: fullscreen triangle. 6: rectangle.
    uint32_t instances = 1;
    bool depth_test = false;
    bool depth_write = false;
    bool blend = false;
  };
  void Draw(const DrawOptions& options) {
    nvrhi::GraphicsPipelineDesc desc;
    desc.VS = options.vertex;
    desc.PS = options.pixel;
    desc.bindingLayouts = {options.bindings.layout};
    desc.renderState.rasterState.setCullNone();
    desc.renderState.depthStencilState.depthTestEnable = options.depth_test;
    desc.renderState.depthStencilState.depthWriteEnable = options.depth_write;
    desc.renderState.depthStencilState.depthFunc =
        nvrhi::ComparisonFunc::GreaterOrEqual;
    if (options.blend) {
      desc.renderState.blendState.targets[0]
          .enableBlend()
          .setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
          .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha);
    }
    const auto& info = options.framebuffer->getFramebufferInfo();
    // The state holds plain pointers, so the handle must outlive its use.
    const auto pipeline = device()->createGraphicsPipeline(desc, info);
    nvrhi::GraphicsState state;
    state.pipeline = pipeline;
    state.framebuffer = options.framebuffer;
    state.bindings = {options.bindings.set};
    state.viewport.addViewportAndScissorRect(info.getViewport());
    commands()->setGraphicsState(state);
    commands()->setPushConstants(&options.push, sizeof(Push));
    commands()->draw(nvrhi::DrawArguments()
                         .setVertexCount(options.vertices)
                         .setInstanceCount(options.instances));
  }

  void Dispatch(std::span<const uint32_t> code, const Bindings& bindings,
                const Push& push, uint32_t x, uint32_t y, uint32_t z) {
    const auto desc =
        nvrhi::ComputePipelineDesc()
            .setComputeShader(Shader(nvrhi::ShaderType::Compute, code, "main"))
            .addBindingLayout(bindings.layout);
    const auto pipeline = device()->createComputePipeline(desc);
    nvrhi::ComputeState state;
    state.pipeline = pipeline;
    state.bindings = {bindings.set};
    commands()->setComputeState(state);
    commands()->setPushConstants(&push, sizeof(push));
    commands()->dispatch(x, y, z);
  }

  // Reads back a 2D texture whose texels are `T`. Call with no open commands.
  template <typename T>
  std::vector<T> Read(nvrhi::ITexture* texture) {
    const nvrhi::TextureDesc& desc = texture->getDesc();
    const auto staging =
        device()->createStagingTexture(desc, nvrhi::CpuAccessMode::Read);
    commands()->open();
    commands()->copyTexture(staging, {}, texture, {});
    Submit();
    device()->waitForIdle();
    size_t pitch = 0;
    const void* const data = device()->mapStagingTexture(
        staging, {}, nvrhi::CpuAccessMode::Read, &pitch);
    std::vector<T> texels(size_t{desc.width} * desc.height);
    for (uint32_t y = 0; y < desc.height; ++y) {
      std::memcpy(&texels[size_t{y} * desc.width],
                  static_cast<const std::byte*>(data) + y * pitch,
                  desc.width * sizeof(T));
    }
    device()->unmapStagingTexture(staging);
    return texels;
  }

 private:
  Logger logger_;
  std::unique_ptr<GraphicsDevice> graphics_;
  nvrhi::CommandListHandle commands_;
};

// Check 2.
TEST_F(GraphicsProbe, GraphicsReadsWhatComputeWrote) {
  constexpr uint32_t kSize = 64;
  const auto texture = device()->createTexture(
      nvrhi::TextureDesc()
          .setWidth(kSize)
          .setHeight(kSize)
          .setFormat(Format::RGBA32_FLOAT)
          .setIsUAV(true)
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  const auto buffer = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(kSize * kSize * sizeof(uint32_t))
          .setStructStride(sizeof(uint32_t))
          .setCanHaveUAVs(true)
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  const auto target = Target(kSize, Format::RGBA32_FLOAT);

  commands()->open();
  Dispatch(shaders::kPatternCs,
           Bind({BindingSetItem::Texture_UAV(0, texture),
                 BindingSetItem::StructuredBuffer_UAV(1, buffer)}),
           {}, kSize / 8, kSize / 8, 1);
  Draw({.vertex = Vertex(shaders::kFullscreenVs),
        .pixel = Pixel(shaders::kPatternPs),
        .bindings = Bind({BindingSetItem::Texture_SRV(0, texture),
                          BindingSetItem::StructuredBuffer_SRV(1, buffer)}),
        .framebuffer = device()->createFramebuffer(
            nvrhi::FramebufferDesc().addColorAttachment(target))});
  Submit();

  const auto texels = Read<Vec4>(target);
  for (uint32_t y = 0; y < kSize; ++y) {
    for (uint32_t x = 0; x < kSize; ++x) {
      ASSERT_EQ(texels[y * kSize + x], Vec4(x, y, x * y, x * 1000 + y))
          << x << ", " << y;
    }
  }
}

// Check 3.
TEST_F(GraphicsProbe, SamplesShadowCascades) {
  constexpr uint32_t kCascades = 4;
  const auto maps = Target(2048, Format::D32, 1, kCascades);
  const auto target = Target(64, Format::RGBA32_FLOAT);
  const auto sampler = device()->createSampler(
      nvrhi::SamplerDesc()
          .setAllFilters(true)
          .setAllAddressModes(nvrhi::SamplerAddressMode::Clamp)
          .setReductionType(nvrhi::SamplerReductionType::Comparison));

  // In cascade i, the left half holds an occluder at depth 0.2 * (i + 1).
  const auto occluder_depth = [](uint32_t cascade) {
    return 0.2f * static_cast<float>(cascade + 1);
  };
  commands()->open();
  commands()->clearDepthStencilTexture(maps, nvrhi::AllSubresources, true, 0.0f,
                                       false, 0);
  for (uint32_t i = 0; i < kCascades; ++i) {
    Draw({.vertex = Vertex(shaders::kRectangleVs),
          .bindings = Bind({}),
          .framebuffer = device()->createFramebuffer(
              nvrhi::FramebufferDesc().setDepthAttachment(
                  maps, nvrhi::TextureSubresourceSet(0, 1, i, 1))),
          .push = {.a = {-1, -1, 0, 1}, .b = Vec4(occluder_depth(i))},
          .vertices = 6,
          .depth_test = true,
          .depth_write = true});
  }
  Submit();

  const Bindings bindings = Bind({BindingSetItem::Texture_SRV(2, maps),
                                  BindingSetItem::Sampler(0, sampler)});
  // The comparison is "less": 1 means that the occluder is nearer.
  for (const bool behind : {true, false}) {
    Push push;
    for (uint32_t i = 0; i < kCascades; ++i) {
      push.b[static_cast<int>(i)] =
          occluder_depth(i) + (behind ? -0.05f : 0.05f);
    }
    commands()->open();
    Draw({.vertex = Vertex(shaders::kFullscreenVs),
          .pixel = Pixel(shaders::kCascadePs),
          .bindings = bindings,
          .framebuffer = device()->createFramebuffer(
              nvrhi::FramebufferDesc().addColorAttachment(target)),
          .push = push});
    Submit();
    const auto texels = Read<Vec4>(target);
    for (uint32_t y = 0; y < 64; ++y) {
      for (uint32_t x = 0; x < 64; ++x) {
        ASSERT_EQ(texels[y * 64 + x], Vec4(behind && x < 32 ? 1.0f : 0.0f))
            << x << ", " << y;
      }
    }
  }
}

// Check 4.
TEST_F(GraphicsProbe, ResolvesColorAndReadsDepthSample) {
  constexpr uint32_t kSize = 64;
  const auto color = Target(kSize, Format::RGBA16_FLOAT, 4);
  const auto depth = Target(kSize, Format::D32, 4);
  const auto resolved = Target(kSize, Format::RGBA16_FLOAT);
  const auto depth_sample = Target(kSize, Format::R32_FLOAT);

  commands()->open();
  commands()->clearTextureFloat(color, nvrhi::AllSubresources,
                                nvrhi::Color(0.0f));
  commands()->clearDepthStencilTexture(depth, nvrhi::AllSubresources, true,
                                       0.0f, false, 0);
  // The right edge crosses the middle of pixel column 32. In the standard
  // pattern, that covers 2 of 4 samples, among them sample 0.
  constexpr float kEdge = 32.5f / kSize * 2 - 1;
  Draw({.vertex = Vertex(shaders::kRectangleVs),
        .pixel = Pixel(shaders::kConstantPs),
        .bindings = Bind({}),
        .framebuffer =
            device()->createFramebuffer(nvrhi::FramebufferDesc()
                                            .addColorAttachment(color)
                                            .setDepthAttachment(depth)),
        // The shader reads the first row, which is x of each column.
        .push = {.matrix = Mat4(4, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0),
                 .a = {-1, -1, kEdge, 1},
                 .b = Vec4(0.75f)},
        .vertices = 6,
        .depth_test = true,
        .depth_write = true});
  commands()->resolveTexture(resolved, nvrhi::AllSubresources, color,
                             nvrhi::AllSubresources);
  Draw({.vertex = Vertex(shaders::kFullscreenVs),
        .pixel = Pixel(shaders::kDepthSamplePs),
        .bindings = Bind({BindingSetItem::Texture_SRV(3, depth)}),
        .framebuffer = device()->createFramebuffer(
            nvrhi::FramebufferDesc().addColorAttachment(depth_sample))});
  Submit();

  const auto colors = Read<std::array<uint16_t, 4>>(resolved);
  const auto depths = Read<float>(depth_sample);
  constexpr uint16_t kFour = 0x4400;  // As 16-bit float.
  constexpr uint16_t kTwo = 0x4000;
  for (uint32_t y = 0; y < kSize; ++y) {
    for (uint32_t x = 0; x < kSize; ++x) {
      const size_t i = y * kSize + x;
      ASSERT_EQ(colors[i][0], x < 32    ? kFour
                              : x == 32 ? kTwo
                                        : 0)
          << x << ", " << y;
      ASSERT_EQ(depths[i], x <= 32 ? 0.75f : 0.0f) << x << ", " << y;
    }
  }
}

// Check 5.
TEST_F(GraphicsProbe, WritesAndSamplesCubemapMips) {
  constexpr uint32_t kMips = 5;
  constexpr uint32_t kLevels = 2 * kMips - 1;
  const auto cube = device()->createTexture(
      nvrhi::TextureDesc()
          .setDimension(nvrhi::TextureDimension::TextureCube)
          .setArraySize(6)
          .setWidth(16)
          .setHeight(16)
          .setMipLevels(kMips)
          .setFormat(Format::RGBA16_FLOAT)
          .setIsUAV(true)
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  const auto values = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(6 * kLevels * sizeof(Vec4))
          .setStructStride(sizeof(Vec4))
          .setCanHaveUAVs(true)
          .enableAutomaticStateTracking(ResourceStates::UnorderedAccess));
  const auto readback = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(6 * kLevels * sizeof(Vec4))
          .setCpuAccess(nvrhi::CpuAccessMode::Read)
          .enableAutomaticStateTracking(ResourceStates::CopyDest));

  commands()->open();
  for (uint32_t mip = 0; mip < kMips; ++mip) {
    Dispatch(shaders::kCubeWriteCs,
             Bind({BindingSetItem::Texture_UAV(
                 2, cube, Format::UNKNOWN,
                 nvrhi::TextureSubresourceSet(mip, 1, 0, 6),
                 nvrhi::TextureDimension::Texture2DArray)}),
             {.b = Vec4(static_cast<float>(mip))}, 16u >> mip, 16u >> mip, 6);
  }
  Dispatch(shaders::kCubeReadCs,
           Bind({BindingSetItem::Texture_SRV(4, cube),
                 BindingSetItem::Sampler(
                     1, device()->createSampler(
                            nvrhi::SamplerDesc().setAllFilters(true))),
                 BindingSetItem::StructuredBuffer_UAV(3, values)}),
           {}, 1, kLevels, 1);
  commands()->copyBuffer(readback, 0, values, 0, 6 * kLevels * sizeof(Vec4));
  Submit();
  device()->waitForIdle();

  std::array<Vec4, size_t{6} * kLevels> result;
  std::memcpy(result.data(),
              device()->mapBuffer(readback, nvrhi::CpuAccessMode::Read),
              sizeof(result));
  device()->unmapBuffer(readback);
  for (uint32_t level = 0; level < kLevels; ++level) {
    for (uint32_t face = 0; face < 6; ++face) {
      const Vec4& value = result[level * 6 + face];
      EXPECT_NEAR(value.x, static_cast<float>(face), 1e-3f);
      EXPECT_NEAR(value.y, static_cast<float>(level) * 0.5f, 1e-3f);
      EXPECT_NEAR(value.z, 0.25f, 1e-3f);
    }
  }
}

// Check 6.
TEST_F(GraphicsProbe, ReversedDepthInstancingAndBlending) {
  constexpr uint32_t kSize = 64;
  const auto color = Target(kSize, Format::RGBA32_FLOAT);
  const auto depth = Target(kSize, Format::D32);
  const auto framebuffer = device()->createFramebuffer(
      nvrhi::FramebufferDesc().addColorAttachment(color).setDepthAttachment(
          depth));
  std::array<Vec4, 8> stripes;
  for (size_t i = 0; i < stripes.size(); ++i) {
    stripes[i] = Vec4(static_cast<float>(i), 0, 0, 1);
  }
  const auto colors = device()->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(sizeof(stripes))
          .setStructStride(sizeof(Vec4))
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  const Bindings empty = Bind({});

  const auto rectangle = [&](const Vec4& area, float at_depth,
                             const Vec4& value, bool blend) {
    Push push = {.a = area, .b = Vec4(at_depth)};
    for (int i = 0; i < 4; ++i) push.matrix[i][0] = value[i];
    Draw({.vertex = Vertex(shaders::kRectangleVs),
          .pixel = Pixel(shaders::kConstantPs),
          .bindings = empty,
          .framebuffer = framebuffer,
          .push = push,
          .vertices = 6,
          .depth_test = true,
          .depth_write = !blend,
          .blend = blend});
  };

  commands()->open();
  commands()->writeBuffer(colors, stripes.data(), sizeof(stripes));
  commands()->clearTextureFloat(color, nvrhi::AllSubresources,
                                nvrhi::Color(0.0f));
  commands()->clearDepthStencilTexture(depth, nvrhi::AllSubresources, true,
                                       0.0f, false, 0);
  // Stripes at depth 0.5, then nearer over the bottom half, then farther over
  // everything, which must stay hidden, then half transparent on the left.
  Draw({.vertex = Vertex(shaders::kStripesVs),
        .pixel = Pixel(shaders::kStripesPs),
        .bindings = Bind({BindingSetItem::StructuredBuffer_SRV(5, colors)}),
        .framebuffer = framebuffer,
        .vertices = 6,
        .instances = 8,
        .depth_test = true,
        .depth_write = true});
  rectangle({-1, -1, 1, 0}, 0.9f, {0, 8, 0, 1}, false);
  rectangle({-1, -1, 1, 1}, 0.1f, {99, 99, 99, 1}, false);
  rectangle({-1, -1, 0, 1}, 0.95f, {0, 0, 2, 0.5f}, true);
  Submit();

  const auto texels = Read<Vec4>(color);
  for (uint32_t y = 0; y < kSize; ++y) {
    for (uint32_t x = 0; x < kSize; ++x) {
      const uint32_t stripe = x / 8;
      Vec3 expected =
          y < 32 ? Vec3(static_cast<float>(stripe), 0, 0) : Vec3(0, 8, 0);
      if (x < 32) expected = expected * 0.5f + Vec3(0, 0, 1);
      ASSERT_EQ(Vec3(texels[y * kSize + x]), expected) << x << ", " << y;
    }
  }
}

// The scene for the load test and the timers. Meshes are spheres.
class LoadScene {
 public:
  static constexpr uint32_t kSegments = 25;
  static constexpr uint32_t kRings = 11;
  // The rings at the poles are half as many triangles.
  static constexpr uint32_t kTriangles = kSegments * (kRings - 1) * 2;

  struct MeshVertex {
    Vec3 position;
    Vec3 normal;
  };

  static std::vector<MeshVertex> Vertices() {
    std::vector<MeshVertex> vertices;
    for (uint32_t ring = 0; ring <= kRings; ++ring) {
      for (uint32_t segment = 0; segment <= kSegments; ++segment) {
        const float theta = glm::pi<float>() * static_cast<float>(ring) /
                            static_cast<float>(kRings);
        const float phi = glm::two_pi<float>() * static_cast<float>(segment) /
                          static_cast<float>(kSegments);
        const Vec3 normal(std::sin(theta) * std::cos(phi), std::cos(theta),
                          std::sin(theta) * std::sin(phi));
        vertices.push_back({normal, normal});
      }
    }
    return vertices;
  }

  static std::vector<uint32_t> Indices() {
    std::vector<uint32_t> indices;
    for (uint32_t ring = 0; ring < kRings; ++ring) {
      for (uint32_t segment = 0; segment < kSegments; ++segment) {
        const uint32_t a = ring * (kSegments + 1) + segment;
        const uint32_t b = a + kSegments + 1;
        if (ring > 0) indices.insert(indices.end(), {a, a + 1, b});
        if (ring + 1 < kRings) {
          indices.insert(indices.end(), {a + 1, b + 1, b});
        }
      }
    }
    return indices;
  }
};

class GraphicsLoadProbe : public GraphicsProbe {
 protected:
  static constexpr uint32_t kObjects = 1000;
  static constexpr uint32_t kCascades = 4;

  // It would dominate the CPU time and leave the GPU idle.
  bool UseValidation() const override { return false; }

  void SetUp() override {
    GraphicsProbe::SetUp();
    if (IsSkipped() || HasFatalFailure()) return;
    const auto vertices = LoadScene::Vertices();
    const auto indices = LoadScene::Indices();
    ASSERT_EQ(indices.size(), size_t{3} * LoadScene::kTriangles);
    index_count_ = static_cast<uint32_t>(indices.size());
    vertex_buffer_ = device()->createBuffer(
        nvrhi::BufferDesc()
            .setByteSize(vertices.size() * sizeof(vertices[0]))
            .setIsVertexBuffer(true)
            .enableAutomaticStateTracking(ResourceStates::VertexBuffer));
    index_buffer_ = device()->createBuffer(
        nvrhi::BufferDesc()
            .setByteSize(indices.size() * sizeof(indices[0]))
            .setIsIndexBuffer(true)
            .enableAutomaticStateTracking(ResourceStates::IndexBuffer));
    commands()->open();
    commands()->writeBuffer(vertex_buffer_, vertices.data(),
                            vertices.size() * sizeof(vertices[0]));
    commands()->writeBuffer(index_buffer_, indices.data(),
                            indices.size() * sizeof(indices[0]));
    Submit();

    shadow_maps_ = Target(2048, Format::D32, 1, kCascades);
    const auto sampler = device()->createSampler(
        nvrhi::SamplerDesc().setAllFilters(true).setReductionType(
            nvrhi::SamplerReductionType::Comparison));
    depth_bindings_ = Bind({});
    color_bindings_ = Bind({BindingSetItem::Texture_SRV(2, shadow_maps_),
                            BindingSetItem::Sampler(0, sampler)});
    const auto full_hd = [&](Format format, uint32_t samples) {
      const bool depth = format == Format::D32;
      return device()->createTexture(
          nvrhi::TextureDesc()
              .setWidth(1920)
              .setHeight(1080)
              .setFormat(format)
              .setSampleCount(samples)
              .setDimension(samples > 1 ? nvrhi::TextureDimension::Texture2DMS
                                        : nvrhi::TextureDimension::Texture2D)
              .setIsRenderTarget(true)
              .setInitialState(depth ? ResourceStates::DepthWrite
                                     : ResourceStates::RenderTarget)
              .setKeepInitialState(true));
    };
    color_ = full_hd(Format::RGBA16_FLOAT, 4);
    depth_ = full_hd(Format::D32, 4);
    resolved_ = full_hd(Format::RGBA16_FLOAT, 1);
    depth_framebuffer_ = device()->createFramebuffer(
        nvrhi::FramebufferDesc().setDepthAttachment(depth_));
    color_framebuffer_ = device()->createFramebuffer(
        nvrhi::FramebufferDesc().addColorAttachment(color_).setDepthAttachment(
            depth_));
    for (uint32_t i = 0; i < kCascades; ++i) {
      shadow_framebuffers_.push_back(device()->createFramebuffer(
          nvrhi::FramebufferDesc().setDepthAttachment(
              shadow_maps_, nvrhi::TextureSubresourceSet(0, 1, i, 1))));
    }
    shadow_pipeline_ = MeshPipeline(shadow_framebuffers_[0], false);
    depth_pipeline_ = MeshPipeline(depth_framebuffer_, false);
    color_pipeline_ = MeshPipeline(color_framebuffer_, true);
  }

  void TearDown() override {
    vertex_buffer_ = index_buffer_ = nullptr;
    shadow_maps_ = color_ = depth_ = resolved_ = nullptr;
    depth_bindings_ = color_bindings_ = {};
    depth_framebuffer_ = color_framebuffer_ = nullptr;
    shadow_framebuffers_.clear();
    shadow_pipeline_ = depth_pipeline_ = color_pipeline_ = nullptr;
    GraphicsProbe::TearDown();
  }

  nvrhi::GraphicsPipelineHandle MeshPipeline(nvrhi::IFramebuffer* framebuffer,
                                             bool with_color) {
    const std::array attributes = {
        nvrhi::VertexAttributeDesc()
            .setName("POSITION")
            .setFormat(Format::RGB32_FLOAT)
            .setOffset(offsetof(LoadScene::MeshVertex, position))
            .setElementStride(sizeof(LoadScene::MeshVertex)),
        nvrhi::VertexAttributeDesc()
            .setName("NORMAL")
            .setFormat(Format::RGB32_FLOAT)
            .setOffset(offsetof(LoadScene::MeshVertex, normal))
            .setElementStride(sizeof(LoadScene::MeshVertex))};
    nvrhi::GraphicsPipelineDesc desc;
    desc.inputLayout =
        device()->createInputLayout(attributes.data(), with_color ? 2 : 1);
    desc.VS = Vertex(with_color ? shaders::kMeshVs : shaders::kMeshDepthVs);
    if (with_color) desc.PS = Pixel(shaders::kMeshPs);
    desc.bindingLayouts = {
        (with_color ? color_bindings_ : depth_bindings_).layout};
    desc.renderState.rasterState.setCullBack().setFrontCounterClockwise(true);
    desc.renderState.depthStencilState.depthWriteEnable = !with_color;
    desc.renderState.depthStencilState.depthFunc =
        with_color ? nvrhi::ComparisonFunc::Equal
                   : nvrhi::ComparisonFunc::Greater;
    return device()->createGraphicsPipeline(desc,
                                            framebuffer->getFramebufferInfo());
  }

  void DrawObjects(nvrhi::IGraphicsPipeline* pipeline,
                   nvrhi::IFramebuffer* framebuffer, const Bindings& bindings,
                   const Mat4& matrix, uint32_t count) {
    nvrhi::GraphicsState state;
    state.pipeline = pipeline;
    state.framebuffer = framebuffer;
    state.bindings = {bindings.set};
    state.vertexBuffers = {
        nvrhi::VertexBufferBinding().setBuffer(vertex_buffer_)};
    state.indexBuffer = nvrhi::IndexBufferBinding()
                            .setBuffer(index_buffer_)
                            .setFormat(Format::R32_UINT);
    state.viewport.addViewportAndScissorRect(
        framebuffer->getFramebufferInfo().getViewport());
    commands()->setGraphicsState(state);
    for (uint32_t i = 0; i < count; ++i) {
      const Vec3 cell(glm::uvec3(i % 25, i / 25 % 4, i / 100));
      const Push push = {
          .matrix = matrix,
          .a = Vec4((cell - Vec3(12, 1.5f, 5)) * Vec3(2.2f, 3, 3), 1.2f)};
      commands()->setPushConstants(&push, sizeof(push));
      commands()->drawIndexed(
          nvrhi::DrawArguments().setVertexCount(index_count_));
    }
  }

  void DrawShadows(uint32_t objects) {
    commands()->clearDepthStencilTexture(shadow_maps_, nvrhi::AllSubresources,
                                         true, 0.0f, false, 0);
    const Mat4 light = OrthographicReversedZ(20, 1, -50, 50) *
                       glm::mat4_cast(QuatFromEulerDegrees({50, 0, 0}));
    for (const auto& framebuffer : shadow_framebuffers_) {
      DrawObjects(shadow_pipeline_, framebuffer, depth_bindings_, light,
                  objects);
    }
  }

  void DrawView(uint32_t objects) {
    const Mat4 view = glm::inverse(
        ComposeTrs({.position = {0, 8, 30},
                    .rotation = QuatFromEulerDegrees({-12, 0, 0})}));
    const Mat4 matrix =
        PerspectiveReversedZ(glm::radians(60.0f), 16.0f / 9.0f, 0.1f) * view;
    commands()->clearTextureFloat(color_, nvrhi::AllSubresources,
                                  nvrhi::Color(0.0f));
    commands()->clearDepthStencilTexture(depth_, nvrhi::AllSubresources, true,
                                         0.0f, false, 0);
    DrawObjects(depth_pipeline_, depth_framebuffer_, depth_bindings_, matrix,
                objects);
    DrawObjects(color_pipeline_, color_framebuffer_, color_bindings_, matrix,
                objects);
    commands()->resolveTexture(resolved_, nvrhi::AllSubresources, color_,
                               nvrhi::AllSubresources);
  }

  nvrhi::ITexture* resolved() { return resolved_; }

 private:
  uint32_t index_count_ = 0;
  nvrhi::BufferHandle vertex_buffer_;
  nvrhi::BufferHandle index_buffer_;
  nvrhi::TextureHandle shadow_maps_;
  nvrhi::TextureHandle color_;
  nvrhi::TextureHandle depth_;
  nvrhi::TextureHandle resolved_;
  Bindings depth_bindings_;
  Bindings color_bindings_;
  nvrhi::FramebufferHandle depth_framebuffer_;
  nvrhi::FramebufferHandle color_framebuffer_;
  std::vector<nvrhi::FramebufferHandle> shadow_framebuffers_;
  nvrhi::GraphicsPipelineHandle shadow_pipeline_;
  nvrhi::GraphicsPipelineHandle depth_pipeline_;
  nvrhi::GraphicsPipelineHandle color_pipeline_;
};

// Check 7.
TEST_F(GraphicsLoadProbe, TimersMeasurePasses) {
  // [pass][few or many objects], best of several runs, in milliseconds.
  std::array<std::array<float, 2>, 2> times;
  for (auto& row : times) row.fill(1e9f);
  for (int run = 0; run < 10; ++run) {
    for (size_t many = 0; many < 2; ++many) {
      const uint32_t objects = many ? kObjects : 10;
      const std::array queries = {device()->createTimerQuery(),
                                  device()->createTimerQuery()};
      commands()->open();
      commands()->beginTimerQuery(queries[0]);
      DrawShadows(objects);
      commands()->endTimerQuery(queries[0]);
      commands()->beginTimerQuery(queries[1]);
      DrawView(objects);
      commands()->endTimerQuery(queries[1]);
      Submit();
      device()->waitForIdle();
      for (size_t pass = 0; pass < 2; ++pass) {
        const float time = device()->getTimerQueryTime(queries[pass]) * 1000;
        times[pass][many] = std::min(times[pass][many], time);
      }
    }
  }
  for (const auto& [few, many] : times) {
    std::cout << "10 objects: " << few << " ms, 1000 objects: " << many
              << " ms\n";
    EXPECT_GT(few, 0.0f);
    EXPECT_GT(many, few);
    EXPECT_LT(many, 1000.0f);
  }
}

// Check 8.
TEST_F(GraphicsLoadProbe, FrameTimeUnderLoad) {
  // Two frames in flight keep the GPU busy, as in a game. When it idles, it
  // lowers its clock and the times mean little.
  using Clock = std::chrono::steady_clock;
  using Milliseconds = std::chrono::duration<float, std::milli>;
  constexpr size_t kFrames = 600;
  constexpr size_t kWarmUp = 100;
  struct Frame {
    nvrhi::TimerQueryHandle timer;
    nvrhi::EventQueryHandle finished;
  };
  std::array<Frame, 2> frames;
  for (Frame& frame : frames) {
    frame.timer = device()->createTimerQuery();
    frame.finished = device()->createEventQuery();
  }
  std::vector<float> gpu_times;
  Milliseconds recording = {};
  Clock::time_point start;
  for (size_t i = 0; i < kFrames; ++i) {
    const Frame& frame = frames[i % 2];
    if (i >= 2) {
      device()->waitEventQuery(frame.finished);
      device()->resetEventQuery(frame.finished);
      const float time = device()->getTimerQueryTime(frame.timer) * 1000;
      device()->resetTimerQuery(frame.timer);
      if (i >= kWarmUp) gpu_times.push_back(time);
    }
    if (i == kWarmUp) start = Clock::now();
    const auto recording_start = Clock::now();
    commands()->open();
    commands()->beginTimerQuery(frame.timer);
    DrawShadows(kObjects);
    DrawView(kObjects);
    commands()->endTimerQuery(frame.timer);
    Submit();
    if (i >= kWarmUp) recording += Clock::now() - recording_start;
    device()->setEventQuery(frame.finished, nvrhi::CommandQueue::Graphics);
    device()->runGarbageCollection();
  }
  device()->waitForIdle();
  constexpr float kMeasured = kFrames - kWarmUp;
  std::ranges::sort(gpu_times);
  std::cout << "GPU time per frame: median " << gpu_times[gpu_times.size() / 2]
            << " ms, 95th percentile " << gpu_times[gpu_times.size() * 95 / 100]
            << " ms\nCPU time to record 6000 draws: "
            << recording.count() / kMeasured << " ms\nTime between frames: "
            << Milliseconds(Clock::now() - start).count() / kMeasured
            << " ms\n";

  // The frame has to show something for the time to mean anything.
  const auto texels = Read<std::array<uint16_t, 4>>(resolved());
  const auto lit = std::ranges::count_if(
      texels, [](const auto& texel) { return texel[0] != 0; });
  std::cout << "Covered: " << 100 * lit / std::ssize(texels) << "%\n";
  EXPECT_GT(lit, std::ssize(texels) / 4);
}

// Check 9.
class GraphicsSoakProbe : public GraphicsProbe {};
TEST_F(GraphicsSoakProbe, CreatingAndDestroyingResourcesDoesNotLeak) {
  const auto frame = [this] {
    const auto target = Target(256, Format::RGBA16_FLOAT);
    const auto buffer = device()->createBuffer(
        nvrhi::BufferDesc()
            .setByteSize(65536)
            .setStructStride(16)
            .enableAutomaticStateTracking(ResourceStates::ShaderResource));
    commands()->open();
    const std::vector<std::byte> data(65536);
    commands()->writeBuffer(buffer, data.data(), data.size());
    Draw({.vertex = Vertex(shaders::kStripesVs),
          .pixel = Pixel(shaders::kStripesPs),
          .bindings = Bind({BindingSetItem::StructuredBuffer_SRV(5, buffer)}),
          .framebuffer = device()->createFramebuffer(
              nvrhi::FramebufferDesc().addColorAttachment(target)),
          .vertices = 6,
          .instances = 8});
    Submit();
    device()->runGarbageCollection();
  };
  const auto run = [&](int frames) {
    for (int i = 0; i < frames; ++i) {
      frame();
      // Stay close to the GPU, as real frames do.
      if (i % 2 == 1) device()->waitForIdle();
    }
    device()->waitForIdle();
    device()->runGarbageCollection();
    return ProcessMemoryBytes();
  };
  const uint64_t warm = run(2000);
  const uint64_t middle = run(4000);
  const uint64_t end = run(4000);
  std::cout << "Memory in MB after 2000, 6000 and 10000 frames: "
            << warm / 1'000'000 << ", " << middle / 1'000'000 << ", "
            << end / 1'000'000 << "\n";
  EXPECT_LT(end, warm + 10'000'000);
}

// Check 1.
class GraphicsWindowProbe : public GraphicsProbe {
 protected:
  void SetUp() override {}

  void TearDown() override {
    GraphicsProbe::TearDown();
    window_.reset();
  }

  // Shows frames for `seconds`. Returns how many were presented.
  int Present(double seconds) {
    const auto start = std::chrono::steady_clock::now();
    int presented = 0;
    while (
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
            .count() < seconds) {
      Window::PollEvents();
      const StatusOr<nvrhi::IFramebuffer*> frame = graphics().BeginFrame();
      if (!frame.ok()) {
        ADD_FAILURE() << frame.status();
        return presented;
      }
      if (!*frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }
      ++total_;
      const float phase = static_cast<float>(total_ % 240) / 240;
      nvrhi::ITexture* const image =
          (*frame)->getDesc().colorAttachments[0].texture;
      commands()->open();
      commands()->clearTextureFloat(image, nvrhi::AllSubresources,
                                    nvrhi::Color(phase, 0.2f, 1 - phase, 1));
      Submit();
      const Status status = graphics().EndFrame();
      if (!status.ok()) {
        ADD_FAILURE() << status;
        return presented;
      }
      ++presented;
    }
    return presented;
  }

  std::unique_ptr<Window> window_;
  int total_ = 0;
};

TEST_F(GraphicsWindowProbe, SurvivesWindowChanges) {
  const char* const seconds_text = std::getenv("MOENGINE_PROBE_SECONDS");
  const double seconds = seconds_text ? std::strtod(seconds_text, nullptr) : 10;

  const StatusOr<void*> vulkan = GraphicsDevice::LoadVulkan(VulkanLibrary());
  ASSERT_TRUE(vulkan.ok()) << vulkan.status();
  StatusOr<std::unique_ptr<Window>> window =
      Window::Create({.title = "moengine graphics probe",
                      .size = {640, 360},
                      .vulkan_get_instance_proc_addr = *vulkan});
  ASSERT_TRUE(window.ok()) << window.status();
  window_ = *std::move(window);
  GraphicsDevice::Options options = DefaultOptions();
  options.window = window_.get();
  ASSERT_EQ(CreateDevice(options), OkStatus());

  EXPECT_GT(Present(1), 10);
  const WindowSize before = window_->FramebufferSize();

  window_->SetFullscreen(true);
  EXPECT_GT(Present(3), 10);
  EXPECT_NE(window_->FramebufferSize(), before);
  window_->SetFullscreen(false);
  EXPECT_GT(Present(3), 10);
  EXPECT_EQ(window_->FramebufferSize(), before);

  for (int i = 0; i < 3; ++i) {
    window_->Minimize();
    Present(1.5);
    EXPECT_TRUE(window_->IsMinimized());
    window_->Restore();
    EXPECT_GT(Present(1.5), 10);
    EXPECT_FALSE(window_->IsMinimized());
  }

  const auto start = std::chrono::steady_clock::now();
  int resizes = 0;
  while (std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
             .count() < seconds) {
    window_->Resize({320 + resizes * 37 % 500, 200 + resizes * 53 % 400});
    ++resizes;
    ASSERT_GT(Present(0.25), 0);
    ASSERT_FALSE(HasFailure());
  }
  std::cout << "Presented " << total_ << " frames, resized " << resizes
            << " times\n";
}

}  // namespace
}  // namespace moengine
