// Measures the renderer with the scene that the budgets in
// docs/design/02-renderer.md are about, and with more lights. Run it in a
// release build on a real GPU:
//
//   build/release/engine/renderer/moengine_render_benchmark

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/renderer/renderer.h"
#include "test_gpu.h"

namespace moengine {
namespace {

constexpr uint32_t kWidth = 1920;
constexpr uint32_t kHeight = 1080;
constexpr int kColumns = 40;
constexpr int kRows = 25;
constexpr int kFrames = 100;

// Has 500 triangles, and a radius of 0.5.
Mesh Sphere() {
  constexpr uint32_t kRings = 11;
  constexpr uint32_t kSegments = 25;
  Mesh mesh;
  for (uint32_t ring = 0; ring <= kRings; ++ring) {
    for (uint32_t segment = 0; segment <= kSegments; ++segment) {
      const float theta =
          std::numbers::pi_v<float> * static_cast<float>(ring) / kRings;
      const float phi = 2 * std::numbers::pi_v<float> *
                        static_cast<float>(segment) / kSegments;
      const Vec3 normal(std::sin(theta) * std::sin(phi), std::cos(theta),
                        std::sin(theta) * std::cos(phi));
      mesh.vertices.push_back({.position = normal * 0.5f, .normal = normal});
      if (ring == kRings || segment == kSegments) continue;
      const uint32_t i = ring * (kSegments + 1) + segment;
      const uint32_t below = i + kSegments + 1;
      if (ring > 0) {
        mesh.indices.insert(mesh.indices.end(), {i, below + 1, i + 1});
      }
      if (ring + 1 < kRings) {
        mesh.indices.insert(mesh.indices.end(), {i, below, below + 1});
      }
    }
  }
  mesh.submeshes = {{.index_count = static_cast<uint32_t>(mesh.indices.size()),
                     .bounds = {.min = Vec3(-0.5f), .max = Vec3(0.5f)}}};
  return mesh;
}

Mesh Floor() {
  Mesh mesh;
  for (const Vec2 corner :
       {Vec2(-1, 1), Vec2(1, 1), Vec2(1, -1), Vec2(-1, -1)}) {
    mesh.vertices.push_back(
        {.position = Vec3(corner.x, 0, corner.y), .normal = Vec3(0, 1, 0)});
  }
  mesh.indices = {0, 1, 2, 0, 2, 3};
  mesh.submeshes = {{.index_count = 6,
                     .bounds = {.min = Vec3(-1, 0, -1), .max = Vec3(1, 0, 1)}}};
  return mesh;
}

class Benchmark {
 public:
  Status Run() {
    logger_.AddSink(std::make_shared<ConsoleLogSink>());
    RegisterMaterialTypes(types_);
    MO_ASSIGN_OR_RETURN(
        renderer_,
        CreateTestRenderer(
            {.logger = &logger_,
             .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
               const auto it = files_.find(id);
               if (it != files_.end()) return it->second;
               return Status(StatusCode::kNotFound, "no such asset");
             }}));
    MO_RETURN_IF_ERROR(BuildScene());
    // The budgets are for the first one.
    for (const auto& [lights, shadows] :
         {std::pair(32, 8), std::pair(32, 0), std::pair(256, 8)}) {
      PlaceLights(lights, shadows);
      std::cout << "\n"
                << lights << " local lights, " << shadows
                << " of them with shadows\n";
      MO_RETURN_IF_ERROR(Measure());
    }
    return OkStatus();
  }

 private:
  AssetId Add(std::string file) {
    const AssetId id = AssetId::Random();
    files_[id] = std::move(file);
    return id;
  }

  Status BuildScene() {
    const AssetId sphere = Add(EncodeMesh(Sphere()));
    const AssetId floor = Add(EncodeMesh(Floor()));
    std::vector<AssetId> materials;
    for (int i = 0; i < 20; ++i) {
      const auto share = static_cast<float>(i) / 19;
      MO_ASSIGN_OR_RETURN(
          std::string file,
          EncodeMaterial(
              types_,
              {.base_color = {.r = share, .g = 0.5f, .b = 1 - share, .a = 1},
               .metallic = i % 2 == 0 ? 0.0f : 1.0f,
               .roughness = 0.2f + 0.7f * share}));
      materials.push_back(Add(std::move(file)));
    }
    scene_.objects.push_back(
        {.mesh = floor,
         .materials = {materials[0]},
         .world_from_object = ComposeTrs({.scale = Vec3(60)})});
    for (int i = 0; i < kColumns * kRows; ++i) {
      const auto column = static_cast<float>(i % kColumns);
      const int row_index = i / kColumns;
      const auto row = static_cast<float>(row_index);
      // Narrower in front, so that all are in the picture.
      const float spread = 0.45f + 0.05f * row;
      scene_.objects.push_back(
          {.mesh = sphere,
           .materials = {materials[static_cast<size_t>(i * 7 % 20)]},
           .world_from_object = ComposeTrs(
               {.position = {(column - (kColumns - 1) / 2.0f) * spread, 0.4f,
                             -1.2f * row},
                .scale = Vec3(0.8f)})});
    }
    scene_.camera = RenderCamera{
        .view_from_world = glm::inverse(
            ComposeTrs({.position = {0, 6, 9},
                        .rotation = QuatFromEulerDegrees({-25, 0, 0})})),
        .settings = {}};
    scene_.directional_lights = {
        {.direction = glm::normalize(Vec3(0.4f, -1, -0.5f)),
         .illuminance = Vec3(3)}};

    // A page of text over a transparent panel that covers the whole picture.
    auto atlas = std::make_shared<OverlayAtlas>(OverlayAtlas{
        .width = 2048,
        .height = 2048,
        .pixels = std::vector<uint8_t>(size_t{2048} * 2048, uint8_t{128})});
    scene_.overlay = {.size = Vec2(kWidth, kHeight),
                      .quads = {{.max = Vec2(kWidth, kHeight),
                                 .color = {.r = 0, .g = 0, .b = 0, .a = 0.3f}}},
                      .atlas = std::move(atlas)};
    for (int i = 0; i < 1000; ++i) {
      const Vec2 corner(20 + i % 50 * 30, 20 + i / 50 * 50);
      scene_.overlay.quads.push_back({.min = corner,
                                      .max = corner + Vec2(24, 32),
                                      .uv_max = Vec2(24, 32) / 2048.0f,
                                      .is_glyph = true});
    }
    return OkStatus();
  }

  void PlaceLights(int count, int shadows) {
    scene_.local_lights.clear();
    for (int i = 0; i < count; ++i) {
      // Spread evenly by the golden ratio.
      const float x = std::fmod(static_cast<float>(i) * 0.618034f, 1.0f);
      const float z =
          (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
      scene_.local_lights.push_back(
          {.position = {(x - 0.5f) * 30, 2.5f, -28 * z},
           .intensity = Vec3(1 + x, 2, 2 + z) * 4.0f,
           .range = 6,
           .cast_shadows = i * shadows / count != (i + 1) * shadows / count,
           .is_spot = i % 2 == 0,
           .direction = {0, -1, 0},
           .inner_angle = 0.6f,
           .outer_angle = 0.9f});
    }
  }

  Status Measure() {
    std::vector<std::pair<std::string, std::vector<float>>> passes;
    std::vector<float> totals;
    std::vector<float> walls;
    for (int frame = 0; frame < kFrames + 10; ++frame) {
      const auto start = std::chrono::steady_clock::now();
      MO_RETURN_IF_ERROR(
          renderer_->RenderImage(scene_, kWidth, kHeight).status());
      const std::chrono::duration<float, std::milli> wall =
          std::chrono::steady_clock::now() - start;
      if (frame < 10) continue;  // Loading, and waking up the GPU.
      walls.push_back(wall.count());
      float total = 0;
      for (const PassTime& pass : renderer_->PassTimes()) {
        auto it = std::ranges::find(passes, pass.name,
                                    &decltype(passes)::value_type::first);
        if (it == passes.end()) {
          it = passes.insert(it, {pass.name, {}});
        }
        it->second.push_back(pass.milliseconds);
        total += pass.milliseconds;
      }
      totals.push_back(total);
    }
    std::printf("%-20s %8s %8s\n", "GPU, ms", "median", "95%");
    for (auto& [name, times] : passes) Print(name, times);
    Print("Total", totals);
    Print("Image, all included", walls);
    return OkStatus();
  }

  static void Print(const std::string& name, std::vector<float>& times) {
    std::ranges::sort(times);
    std::printf("%-20s %8.2f %8.2f\n", name.c_str(),
                static_cast<double>(times[times.size() / 2]),
                static_cast<double>(times[times.size() * 95 / 100]));
  }

  Logger logger_;
  TypeRegistry types_;
  std::map<AssetId, std::string> files_;
  std::unique_ptr<Renderer> renderer_;
  RenderScene scene_;
};

}  // namespace
}  // namespace moengine

// An exception would end the program, which is right for a benchmark.
// NOLINTNEXTLINE(bugprone-exception-escape,misc-const-correctness)
int main() {
  moengine::Benchmark benchmark;
  const moengine::Status status = benchmark.Run();
  if (!status.ok()) std::cerr << status << "\n";
  return status.ok() ? 0 : 1;
}
