// Meshes, materials, textures and environments in GPU memory.

#ifndef MOENGINE_RENDERER_SRC_GPU_ASSETS_H_
#define MOENGINE_RENDERER_SRC_GPU_ASSETS_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "draw_list.h"
#include "moengine/assets/environment_map.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/texture.h"
#include "moengine/core/log.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/renderer/renderer.h"

namespace moengine {

struct GpuMesh {
  nvrhi::BufferHandle vertices;
  nvrhi::BufferHandle indices;  // 32 bits each.
  std::vector<Submesh> submeshes;
};

// What a MaterialOverride can replace. As in scene_data.slang.
struct MaterialFactors {
  Vec4 base_color;
  Vec4 emissive;  // The last number is the strength.
  float metallic;
  float roughness;
  float normal_strength;
  float occlusion_strength;
  float alpha_cutoff;
  std::array<float, 3> unused;
};
static_assert(sizeof(MaterialFactors) == 64);

struct GpuMaterial {
  nvrhi::BindingSetHandle bindings;  // For GpuAssets::material_layout.
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
  MaterialFactors factors = {};
};

struct GpuEnvironment {
  nvrhi::TextureHandle sky;
  nvrhi::TextureHandle specular;
  std::array<Vec3, 9> diffuse = {};
};

// Loads assets when they are first asked for. What cannot be loaded is reported
// once, and replaced.
class GpuAssets : public DrawSource {
 public:
  // `logger` must outlive this.
  GpuAssets(nvrhi::IDevice* device, Renderer::AssetLoader load, Logger& logger);

  // Uploads are recorded to `commands`, which must be open, until the next
  // call. Required before any of the functions below.
  void Begin(nvrhi::ICommandList* commands) { commands_ = commands; }

  DrawMesh FindMesh(const AssetId& id) override;
  DrawMaterial FindMaterial(const AssetId& id) override;
  // A neutral gradient if `id` is nil. Valid until the next call.
  const GpuEnvironment& FindEnvironment(const AssetId& id);

  const GpuMesh& mesh(uint32_t index) const { return meshes_[index]; }
  const GpuMaterial& material(uint32_t index) const {
    return materials_[index];
  }
  nvrhi::IBindingLayout* material_layout() const { return material_layout_; }

  // Loads these again when they are next used.
  void Reload(std::span<const AssetId> ids);

 private:
  struct Slot {
    uint32_t index = 0;
    // Until it has been loaded completely, even if the driver throws.
    bool outdated = true;
  };
  using Slots = std::unordered_map<AssetId, Slot>;

  // Returns the slot of `id`, adding one if there is none.
  template <typename T>
  static Slot& FindSlot(const AssetId& id, Slots& slots, std::vector<T>& items);
  void Report(const AssetId& id, std::string_view kind, const Status& status);

  StatusOr<Mesh> LoadMesh(const AssetId& id) const;
  StatusOr<Material> LoadMaterial(const AssetId& id) const;
  GpuEnvironment LoadEnvironment(const AssetId& id);
  // Null if it cannot be loaded.
  nvrhi::TextureHandle FindTexture(const AssetId& id);

  GpuMesh Upload(const Mesh& mesh);
  GpuMaterial Upload(const Material& material);
  nvrhi::TextureHandle Upload(const Texture& texture);
  nvrhi::TextureHandle Upload(const CubeMap& cube, const char* name);
  GpuEnvironment Upload(const EnvironmentMap& map);
  nvrhi::SamplerHandle FindSampler(const TextureSlot& slot);

  nvrhi::IDevice* const device_;
  const Renderer::AssetLoader load_;
  Logger& logger_;
  TypeRegistry types_;
  nvrhi::ICommandList* commands_ = nullptr;

  nvrhi::BindingLayoutHandle material_layout_;
  nvrhi::TextureHandle white_;
  nvrhi::TextureHandle magenta_;
  std::map<std::array<int, 3>, nvrhi::SamplerHandle> samplers_;

  Slots mesh_slots_;
  std::vector<GpuMesh> meshes_;
  Slots material_slots_;
  std::vector<GpuMaterial> materials_;
  std::unordered_map<AssetId, nvrhi::TextureHandle> textures_;
  // Only the current one, because they are large.
  AssetId environment_id_;
  bool has_environment_ = false;
  GpuEnvironment environment_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_GPU_ASSETS_H_
