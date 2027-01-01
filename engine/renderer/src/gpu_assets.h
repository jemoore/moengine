// Meshes, materials, textures and environments in GPU memory.

#ifndef MOENGINE_RENDERER_SRC_GPU_ASSETS_H_
#define MOENGINE_RENDERER_SRC_GPU_ASSETS_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "draw_list.h"
#include "moengine/assets/asset_cache.h"
#include "moengine/assets/environment_map.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/texture.h"
#include "moengine/core/job_system.h"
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
// once, and replaced. Jobs read and decode the files.
class GpuAssets : public DrawSource {
 public:
  enum class Mode {
    kPoll,  // Uses what is there, and uploads only so much in one frame.
    kWait,  // Waits for each asset.
  };
  // How much Mode::kPoll uploads. The last asset may exceed it.
  static constexpr size_t kMaxUploadPerFrame = size_t{32} << 20;
  // For how many frames an asset that was deleted, or cannot be loaded, is kept
  // after its last use. Enough for views that are drawn in turns.
  static constexpr uint64_t kFramesToKeep = 60;

  // `jobs` may be null, and otherwise must outlive this, like `logger`.
  GpuAssets(nvrhi::IDevice* device, const Renderer::AssetLoader& load,
            JobSystem* jobs, Logger& logger);

  // Begins a frame. Uploads are recorded to `commands`, which must be open,
  // until the next call. Required before any of the functions below. During a
  // frame, they always return the same for the same asset.
  void Begin(nvrhi::ICommandList* commands, Mode mode);

  // Loads everything that the scene uses, as several frames.
  void Preload(nvrhi::ICommandList* commands, const RenderScene& scene);

  // Whether something was asked for in this frame that is not loaded yet.
  bool is_loading() const { return is_loading_; }

  // Without any submeshes until it is loaded.
  DrawMesh FindMesh(const AssetId& id) override;
  // The default material until it is loaded, with all of its textures.
  DrawMaterial FindMaterial(const AssetId& id) override;
  // A neutral gradient if `id` is nil. The previous one until it is loaded.
  // Valid until the next call.
  const GpuEnvironment& FindEnvironment(const AssetId& id);

  // White if `id` is nil, and magenta if it cannot be loaded. Null until it is
  // loaded.
  nvrhi::ITexture* FindTexture(const AssetId& id);

  const GpuMaterial& material(uint32_t index) const {
    return materials_.items[index];
  }
  nvrhi::IBindingLayout* material_layout() const { return material_layout_; }

  // Loads these again when they are next used, because their files have changed
  // or are gone. The previous versions stay in use until then, unless nothing
  // uses them for kFramesToKeep.
  void Reload(std::span<const AssetId> ids);

 private:
  template <typename T>
  struct Slot {
    uint32_t index = 0;
    // Until it has been loaded completely, even if the driver throws.
    bool outdated = true;
    bool has_content = false;       // Maybe outdated.
    bool has_failed = false;        // The content replaces what is missing.
    uint64_t last_look = 0;         // The frame in which this was last updated.
    uint64_t last_use = 0;          // The frame in which this was last found.
    AssetHandle<T> request;         // Empty unless it is being loaded.
    std::vector<AssetId> textures;  // For materials: those in use.
  };
  template <typename T>
  using Slots = std::unordered_map<AssetId, Slot<T>>;
  // What the slots refer to by index.
  template <typename Item>
  struct Items {
    std::vector<Item> items;
    std::vector<uint32_t> free;  // Those that no slot refers to.
  };
  struct GpuTextureSlot {
    nvrhi::TextureHandle texture;  // Null if it cannot be loaded.
    bool outdated = true;
    bool has_failed = false;
    uint64_t last_look = 0;
    uint64_t last_use = 0;
    AssetHandle<Texture> request;
  };

  // Returns the slot of `id`, adding one if there is none.
  template <typename T, typename Item>
  Slot<T>& FindSlot(const AssetId& id, Slots<T>& slots,
                    Items<Item>& items) const;
  // Removes what would be loaded again anyway, and has not been used for
  // kFramesToKeep. Otherwise all assets that were ever deleted would stay.
  void RemoveUnused();
  // Starts loading if `request` is empty. True once it is no longer loading and
  // may be uploaded.
  template <typename T>
  bool IsReady(const AssetId& id, AssetCache<T>& cache,
               AssetHandle<T>& request);
  void Update(const AssetId& id, Slot<Mesh>& slot);
  void Update(const AssetId& id, Slot<Material>& slot);
  void Report(const AssetId& id, std::string_view kind, const Status& status);

  // False while it is loading. Then its texture is that of the last version.
  bool UpdateTexture(const AssetId& id);

  // The textures of one color, unless they exist.
  void CreateColors();
  GpuMesh Upload(const Mesh& mesh);
  GpuMaterial Upload(const Material& material);
  nvrhi::TextureHandle Upload(const Texture& texture);
  nvrhi::TextureHandle Upload(const CubeMap& cube, const char* name);
  GpuEnvironment Upload(const EnvironmentMap& map);
  nvrhi::SamplerHandle FindSampler(const TextureSlot& slot);

  nvrhi::IDevice* const device_;
  Logger& logger_;
  TypeRegistry types_;
  const bool always_waits_;
  nvrhi::ICommandList* commands_ = nullptr;
  Mode mode_ = Mode::kWait;
  uint64_t frame_ = 0;
  size_t uploaded_ = 0;  // Bytes in this frame.
  bool is_loading_ = false;

  // Before the slots, so that nothing refers to what has not started to load
  // when these are destroyed.
  AssetCache<Mesh> mesh_cache_;
  AssetCache<Material> material_cache_;
  AssetCache<Texture> texture_cache_;
  AssetCache<EnvironmentMap> environment_cache_;

  nvrhi::BindingLayoutHandle material_layout_;
  nvrhi::TextureHandle white_;
  nvrhi::TextureHandle magenta_;
  std::map<std::array<int, 3>, nvrhi::SamplerHandle> samplers_;

  Slots<Mesh> mesh_slots_;
  Items<GpuMesh> meshes_;
  Slots<Material> material_slots_;
  Items<GpuMaterial> materials_;
  std::unordered_map<AssetId, GpuTextureSlot> textures_;
  // Only the current one, because they are large.
  std::optional<AssetId> environment_id_;  // Nothing if it is outdated.
  GpuEnvironment environment_;
  AssetId requested_environment_;
  AssetHandle<EnvironmentMap> environment_request_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_GPU_ASSETS_H_
