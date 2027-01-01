#include "gpu_assets.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>
#include <string>
#include <utility>

namespace moengine {
namespace {

using nvrhi::Format;
using nvrhi::ResourceStates;

constexpr uint32_t kTextureSlots = 5;

// As in scene_data.slang.
struct TextureTransform {
  Vec4 rows[2];
};
struct MaterialConstants {
  MaterialFactors factors;
  uint32_t has_normal_texture;
  uint32_t is_unlit;
  uint32_t is_blended;
  uint32_t unused;
  TextureTransform transforms[kTextureSlots];
};
static_assert(sizeof(MaterialConstants) == 80 + kTextureSlots * 32);

TextureTransform TransformOf(const TextureSlot& slot) {
  // As in the glTF extension KHR_texture_transform.
  const float sine = std::sin(slot.rotation);
  const float cosine = std::cos(slot.rotation);
  return {
      {Vec4(cosine * slot.scale.x, sine * slot.scale.y, slot.offset.x,
            static_cast<float>(slot.uv_set)),
       Vec4(-sine * slot.scale.x, cosine * slot.scale.y, slot.offset.y, 0)}};
}

nvrhi::SamplerAddressMode AddressMode(TextureWrap wrap) {
  switch (wrap) {
    case TextureWrap::kMirror:
      return nvrhi::SamplerAddressMode::Mirror;
    case TextureWrap::kClamp:
      return nvrhi::SamplerAddressMode::Clamp;
    case TextureWrap::kRepeat:
      break;
  }
  return nvrhi::SamplerAddressMode::Repeat;
}

// Shown in place of a mesh that cannot be loaded.
Mesh UnitCube() {
  Mesh mesh;
  for (int axis = 0; axis < 3; ++axis) {
    for (const float sign : {-1.0f, 1.0f}) {
      Vec3 normal(0);
      normal[axis] = sign;
      Vec3 right(0);
      right[(axis + 1) % 3] = 1;
      const Vec3 up = glm::cross(normal, right);
      const auto first = static_cast<uint32_t>(mesh.vertices.size());
      for (const Vec2 corner :
           {Vec2(-1, -1), Vec2(1, -1), Vec2(1, 1), Vec2(-1, 1)}) {
        mesh.vertices.push_back(
            {.position = (normal + right * corner.x + up * corner.y) * 0.5f,
             .normal = normal,
             .tangent = Vec4(right, 1)});
      }
      for (const uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        mesh.indices.push_back(first + i);
      }
    }
  }
  mesh.submeshes.push_back(
      {.index_count = static_cast<uint32_t>(mesh.indices.size()),
       .bounds = {.min = Vec3(-0.5f), .max = Vec3(0.5f)}});
  return mesh;
}

// How much of a gradient from bottom to top is left after a surface with this
// roughness has blurred it.
float GradientLeft(float roughness) {
  if (roughness <= 0) return 1;
  const float a2 = roughness * roughness * roughness * roughness;
  constexpr int kSteps = 512;
  float sum = 0;
  float weights = 0;
  for (int i = 0; i < kSteps; ++i) {
    // As in EnvironmentBuilder: the surface is seen from straight ahead.
    const float random = (static_cast<float>(i) + 0.5f) / kSteps;
    const float cos2 = (1 - random) / (1 + (a2 - 1) * random);
    const float n_dot_l = 2 * cos2 - 1;
    if (n_dot_l <= 0) continue;
    sum += n_dot_l * n_dot_l;
    weights += n_dot_l;
  }
  return sum / weights;
}

// Bright above and darker below, without any color.
EnvironmentMap NeutralEnvironment() {
  constexpr float kHorizon = 0.6f;
  constexpr float kSlope = 0.4f;
  const auto fill = [](uint32_t levels, auto&& left) {
    CubeMap cube{.size = kMinCubeSize, .mips = {}};
    for (uint32_t level = 0; level < levels; ++level) {
      const uint32_t size = MipSize(cube.size, level);
      const float slope = kSlope * left(level);
      std::string& pixels = cube.mips.emplace_back();
      for (uint32_t i = 0; i < 6 * size * size; ++i) {
        const float scale = 1 / static_cast<float>(size);
        const Vec3 direction = glm::normalize(CubeDirection(
            i / (size * size), (static_cast<float>(i % size) + 0.5f) * scale,
            (static_cast<float>(i / size % size) + 0.5f) * scale));
        const uint64_t pixel =
            glm::packHalf4x16(Vec4(Vec3(kHorizon + slope * direction.y), 1));
        pixels.append(reinterpret_cast<const char*>(&pixel), sizeof(pixel));
      }
    }
    return cube;
  };
  EnvironmentMap map;
  map.sky = fill(FullMipCount(kMinCubeSize, kMinCubeSize),
                 [](uint32_t) { return 1.0f; });
  map.specular = fill(kSpecularLevels, [](uint32_t level) {
    return GradientLeft(static_cast<float>(level) / (kSpecularLevels - 1));
  });
  // A matte surface keeps two thirds of a gradient.
  map.diffuse[0] = Vec3(kHorizon);
  map.diffuse[1] = Vec3(kSlope * 2 / 3);
  return map;
}

std::array<const TextureSlot*, kTextureSlots> TexturesOf(
    const Material& material) {
  return {&material.base_color_texture, &material.metallic_roughness_texture,
          &material.normal_texture, &material.occlusion_texture,
          &material.emissive_texture};
}

// Reads a file and decodes it.
template <typename T, typename Decode>
AssetCache<T>::Loader LoaderOf(const Renderer::AssetLoader& load,
                               Decode decode) {
  return [load, decode](const AssetId& id) -> StatusOr<T> {
    MO_ASSIGN_OR_RETURN(const std::string file, load(id));
    return decode(file);
  };
}

}  // namespace

GpuAssets::GpuAssets(nvrhi::IDevice* device, const Renderer::AssetLoader& load,
                     JobSystem* jobs, Logger& logger)
    : device_(device),
      logger_(logger),
      always_waits_(!jobs || jobs->worker_count() == 0),
      mesh_cache_(jobs, LoaderOf<Mesh>(load, DecodeMesh)),
      material_cache_(jobs, LoaderOf<Material>(load,
                                               [this](std::string_view file) {
                                                 return DecodeMaterial(types_,
                                                                       file);
                                               })),
      texture_cache_(jobs, LoaderOf<Texture>(load, DecodeTexture)),
      environment_cache_(jobs,
                         LoaderOf<EnvironmentMap>(load, DecodeEnvironmentMap)) {
  RegisterMaterialTypes(types_);
  nvrhi::BindingLayoutDesc desc;
  desc.setVisibility(nvrhi::ShaderType::Pixel)
      .setRegisterSpaceAndDescriptorSet(1)
      .addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    desc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(i));
    desc.addItem(nvrhi::BindingLayoutItem::Sampler(i));
  }
  material_layout_ = device_->createBindingLayout(desc);
}

void GpuAssets::Begin(nvrhi::ICommandList* commands, Mode mode) {
  commands_ = commands;
  mode_ = always_waits_ ? Mode::kWait : mode;
  ++frame_;
  uploaded_ = 0;
  is_loading_ = false;
  if (frame_ % kFramesToKeep == 0) RemoveUnused();
}

void GpuAssets::RemoveUnused() {
  const auto is_unused = [&](const auto& slot) {
    return (slot.outdated || slot.has_failed) &&
           frame_ - slot.last_use > kFramesToKeep;
  };
  const auto remove = [&]<typename T, typename Item>(Slots<T>& slots,
                                                     Items<Item>& items) {
    std::erase_if(slots, [&](const auto& entry) {
      const Slot<T>& slot = entry.second;
      if (!is_unused(slot)) return false;
      items.items[slot.index] = {};
      items.free.push_back(slot.index);
      return true;
    });
  };
  remove(mesh_slots_, meshes_);
  remove(material_slots_, materials_);
  // Materials that use a texture have a reference of their own.
  std::erase_if(textures_,
                [&](const auto& entry) { return is_unused(entry.second); });
}

void GpuAssets::Preload(nvrhi::ICommandList* commands,
                        const RenderScene& scene) {
  const auto find_all = [&](Mode mode) {
    Begin(commands, mode);
    for (const RenderObject& object : scene.objects) {
      FindMesh(object.mesh);
      for (const AssetId& material : object.materials) FindMaterial(material);
    }
    FindEnvironment(scene.environment.hdri.id);
    for (const OverlayQuad& quad : scene.overlay.quads) {
      FindTexture(quad.texture);
    }
  };
  // First start all, because waiting for one after the other would leave most
  // workers without work. Only materials know the textures.
  find_all(Mode::kPoll);
  for (const auto& [id, slot] : material_slots_) {
    if (!slot.request.is_empty()) material_cache_.Wait(slot.request);
  }
  find_all(Mode::kPoll);
  find_all(Mode::kWait);
}

template <typename T, typename Item>
GpuAssets::Slot<T>& GpuAssets::FindSlot(const AssetId& id, Slots<T>& slots,
                                        Items<Item>& items) const {
  const auto [it, is_new] = slots.try_emplace(id);
  if (is_new && !items.free.empty()) {
    it->second.index = items.free.back();
    items.free.pop_back();
  } else if (is_new) {
    it->second.index = static_cast<uint32_t>(items.items.size());
    items.items.emplace_back();
  }
  it->second.last_use = frame_;
  return it->second;
}

template <typename T>
bool GpuAssets::IsReady(const AssetId& id, AssetCache<T>& cache,
                        AssetHandle<T>& request) {
  if (request.is_empty()) request = cache.Load(id);
  if (mode_ == Mode::kWait) {
    cache.Wait(request);
    return true;
  }
  const bool is_ready =
      request.state() != AssetState::kLoading && uploaded_ < kMaxUploadPerFrame;
  is_loading_ |= !is_ready;
  return is_ready;
}

void GpuAssets::Report(const AssetId& id, std::string_view kind,
                       const Status& status) {
  logger_.Error("renderer", "Cannot load an asset",
                {{"type", std::string(kind)},
                 {"asset", id.ToString()},
                 {"reason", status.message()}});
}

DrawMesh GpuAssets::FindMesh(const AssetId& id) {
  Slot<Mesh>& slot = FindSlot(id, mesh_slots_, meshes_);
  // Only once in a frame. Otherwise the mesh could change after it has been
  // added to one of the lists of what to draw.
  if (slot.outdated && slot.last_look != frame_) {
    slot.last_look = frame_;
    Update(id, slot);
  }
  const GpuMesh& mesh = meshes_.items[slot.index];
  return {.index = slot.index,
          .submeshes = mesh.submeshes,
          .vertices = mesh.vertices,
          .indices = mesh.indices};
}

void GpuAssets::Update(const AssetId& id, Slot<Mesh>& slot) {
  if (!IsReady(id, mesh_cache_, slot.request)) return;
  const Mesh* const mesh = slot.request.get();
  slot.has_failed = mesh == nullptr;
  if (mesh) {
    meshes_.items[slot.index] = Upload(*mesh);
  } else {
    Report(id, "mesh", slot.request.status());
    meshes_.items[slot.index] = Upload(UnitCube());
  }
  slot.request = {};
  slot.has_content = true;
  slot.outdated = false;
}

DrawMaterial GpuAssets::FindMaterial(const AssetId& id) {
  Slot<Material>& slot = FindSlot(id, material_slots_, materials_);
  if (slot.outdated && slot.last_look != frame_) {
    slot.last_look = frame_;
    Update(id, slot);
  }
  if (!slot.has_content) return FindMaterial(AssetId());
  return {.index = slot.index,
          .alpha_mode = materials_.items[slot.index].alpha_mode,
          .double_sided = materials_.items[slot.index].double_sided};
}

void GpuAssets::Update(const AssetId& id, Slot<Material>& slot) {
  Material material;
  bool has_failed = false;
  if (id.is_nil()) {
    material.base_color = {.r = 0.5f, .g = 0.5f, .b = 0.5f};
  } else {
    if (!IsReady(id, material_cache_, slot.request)) return;
    if (const Material* const loaded = slot.request.get()) {
      material = *loaded;
    } else {
      has_failed = true;
      Report(id, "material", slot.request.status());
      material.base_color = {.r = 1, .g = 0, .b = 1};
      material.unlit = true;
    }
  }
  std::vector<AssetId> textures;
  bool has_textures = true;
  for (const TextureSlot* const texture : TexturesOf(material)) {
    if (texture->texture.id.is_nil()) continue;
    textures.push_back(texture->texture.id);
    // Not only until the first one that is missing, so that all are loaded at
    // the same time.
    has_textures &= UpdateTexture(texture->texture.id);
  }
  if (!has_textures) return;
  materials_.items[slot.index] = Upload(material);
  slot.textures = std::move(textures);
  slot.has_failed = has_failed;
  slot.request = {};
  slot.has_content = true;
  slot.outdated = false;
}

bool GpuAssets::UpdateTexture(const AssetId& id) {
  GpuTextureSlot& slot = textures_[id];
  slot.last_use = frame_;
  if (!slot.outdated) return true;
  // Another material has asked in this frame.
  if (slot.last_look == frame_) return false;
  slot.last_look = frame_;
  if (!IsReady(id, texture_cache_, slot.request)) return false;
  const Texture* const texture = slot.request.get();
  slot.has_failed = texture == nullptr;
  if (texture) {
    slot.texture = Upload(*texture);
  } else {
    Report(id, "texture", slot.request.status());
    slot.texture = nullptr;
  }
  slot.request = {};
  slot.outdated = false;
  return true;
}

void GpuAssets::CreateColors() {
  if (white_) return;
  const auto pixel = [&](char green) {
    return Upload(Texture{.format = TextureFormat::kRgba8,
                          .width = 1,
                          .height = 1,
                          .mips = {{'\xff', green, '\xff', '\xff'}}});
  };
  white_ = pixel('\xff');
  magenta_ = pixel('\0');
}

nvrhi::ITexture* GpuAssets::FindTexture(const AssetId& id) {
  CreateColors();
  if (id.is_nil()) return white_;
  const bool is_done = UpdateTexture(id);
  const nvrhi::TextureHandle& texture = textures_[id].texture;
  if (texture) return texture;
  return is_done ? magenta_.Get() : nullptr;
}

const GpuEnvironment& GpuAssets::FindEnvironment(const AssetId& id) {
  if (environment_id_ == id) return environment_;
  if (id.is_nil()) {
    environment_ = Upload(NeutralEnvironment());
    environment_id_ = id;
    return environment_;
  }
  if (requested_environment_ != id) environment_request_ = {};
  requested_environment_ = id;
  if (!IsReady(id, environment_cache_, environment_request_)) {
    if (!environment_.sky) environment_ = Upload(NeutralEnvironment());
    return environment_;
  }
  environment_id_ = std::nullopt;
  if (const EnvironmentMap* const map = environment_request_.get()) {
    environment_ = Upload(*map);
  } else {
    Report(id, "environment", environment_request_.status());
    environment_ = Upload(NeutralEnvironment());
  }
  environment_request_ = {};
  environment_id_ = id;
  return environment_;
}

void GpuAssets::Reload(std::span<const AssetId> ids) {
  const auto reload = [](const AssetId& id, auto& cache, auto& slots) {
    cache.Forget(id);
    const auto it = slots.find(id);
    if (it == slots.end()) return;
    it->second.outdated = true;
    it->second.request = {};
  };
  for (const AssetId& id : ids) {
    reload(id, mesh_cache_, mesh_slots_);
    reload(id, material_cache_, material_slots_);
    reload(id, texture_cache_, textures_);
    for (auto& [material, slot] : material_slots_) {
      slot.outdated |= std::ranges::count(slot.textures, id) > 0;
    }
    environment_cache_.Forget(id);
    if (environment_id_ == id) environment_id_ = std::nullopt;
    if (requested_environment_ == id) environment_request_ = {};
  }
}

GpuMesh GpuAssets::Upload(const Mesh& mesh) {
  const auto create = [&](const void* data, size_t size, bool is_index) {
    nvrhi::BufferDesc desc;
    // Buffers must not be empty.
    desc.setByteSize(std::max<size_t>(size, 4))
        .setDebugName(is_index ? "Indices" : "Vertices")
        .enableAutomaticStateTracking(is_index ? ResourceStates::IndexBuffer
                                               : ResourceStates::VertexBuffer);
    desc.isIndexBuffer = is_index;
    desc.isVertexBuffer = !is_index;
    nvrhi::BufferHandle buffer = device_->createBuffer(desc);
    if (size > 0) commands_->writeBuffer(buffer, data, size);
    uploaded_ += size;
    return buffer;
  };
  return {.vertices = create(mesh.vertices.data(),
                             mesh.vertices.size() * sizeof(Vertex), false),
          .indices = create(mesh.indices.data(),
                            mesh.indices.size() * sizeof(uint32_t), true),
          .submeshes = mesh.submeshes};
}

nvrhi::TextureHandle GpuAssets::Upload(const Texture& texture) {
  nvrhi::TextureHandle result = device_->createTexture(
      nvrhi::TextureDesc()
          .setWidth(texture.width)
          .setHeight(texture.height)
          .setMipLevels(static_cast<uint32_t>(texture.mips.size()))
          .setFormat(texture.format == TextureFormat::kRgba8Srgb
                         ? Format::SRGBA8_UNORM
                         : Format::RGBA8_UNORM)
          .setDebugName("Texture")
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  for (uint32_t level = 0; level < texture.mips.size(); ++level) {
    commands_->writeTexture(result, 0, level, texture.mips[level].data(),
                            size_t{MipSize(texture.width, level)} * 4);
    uploaded_ += texture.mips[level].size();
  }
  return result;
}

nvrhi::TextureHandle GpuAssets::Upload(const CubeMap& cube, const char* name) {
  nvrhi::TextureHandle result = device_->createTexture(
      nvrhi::TextureDesc()
          .setDimension(nvrhi::TextureDimension::TextureCube)
          .setWidth(cube.size)
          .setHeight(cube.size)
          .setArraySize(6)
          .setMipLevels(static_cast<uint32_t>(cube.mips.size()))
          .setFormat(Format::RGBA16_FLOAT)
          .setDebugName(name)
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  for (uint32_t level = 0; level < cube.mips.size(); ++level) {
    const size_t pitch = size_t{MipSize(cube.size, level)} * 8;
    const size_t face_size = pitch * MipSize(cube.size, level);
    for (uint32_t face = 0; face < 6; ++face) {
      commands_->writeTexture(result, face, level,
                              cube.mips[level].data() + face * face_size,
                              pitch);
    }
    uploaded_ += cube.mips[level].size();
  }
  return result;
}

GpuEnvironment GpuAssets::Upload(const EnvironmentMap& map) {
  return {.sky = Upload(map.sky, "Sky"),
          .specular = Upload(map.specular, "Reflections"),
          .diffuse = map.diffuse};
}

nvrhi::SamplerHandle GpuAssets::FindSampler(const TextureSlot& slot) {
  nvrhi::SamplerHandle& sampler =
      samplers_[{static_cast<int>(slot.wrap_u), static_cast<int>(slot.wrap_v),
                 static_cast<int>(slot.filter)}];
  if (!sampler) {
    const bool linear = slot.filter == TextureFilter::kLinear;
    sampler =
        device_->createSampler(nvrhi::SamplerDesc()
                                   .setMinFilter(linear)
                                   .setMagFilter(linear)
                                   .setMaxAnisotropy(linear ? 8.0f : 1.0f)
                                   .setAddressU(AddressMode(slot.wrap_u))
                                   .setAddressV(AddressMode(slot.wrap_v)));
  }
  return sampler;
}

GpuMaterial GpuAssets::Upload(const Material& material) {
  CreateColors();
  const std::array<const TextureSlot*, kTextureSlots> slots =
      TexturesOf(material);
  std::array<nvrhi::TextureHandle, kTextureSlots> textures;
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    const AssetId& id = slots[i]->texture.id;
    if (!id.is_nil()) textures[i] = textures_[id].texture;
  }
  const bool has_normal_texture = textures[2] != nullptr;
  if (!textures[0] && !slots[0]->texture.id.is_nil()) textures[0] = magenta_;

  const Color& color = material.base_color;
  const MaterialFactors factors{
      .base_color = Vec4(color.r, color.g, color.b, color.a),
      .emissive = Vec4(material.emissive, material.emissive_strength),
      .metallic = material.metallic,
      .roughness = material.roughness,
      .normal_strength = material.normal_strength,
      .occlusion_strength = material.occlusion_strength,
      .alpha_cutoff = material.alpha_cutoff,
      .unused = {}};
  MaterialConstants constants{
      .factors = factors,
      .has_normal_texture = has_normal_texture ? 1u : 0u,
      .is_unlit = material.unlit ? 1u : 0u,
      .is_blended = material.alpha_mode == AlphaMode::kBlend ? 1u : 0u,
      .unused = 0,
      .transforms = {}};
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    constants.transforms[i] = TransformOf(*slots[i]);
  }
  const nvrhi::BufferHandle buffer = device_->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(sizeof(constants))
          .setIsConstantBuffer(true)
          .setDebugName("Material")
          .enableAutomaticStateTracking(ResourceStates::ConstantBuffer));
  commands_->writeBuffer(buffer, &constants, sizeof(constants));

  nvrhi::BindingSetDesc bindings;
  bindings.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, buffer));
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    bindings.addItem(nvrhi::BindingSetItem::Texture_SRV(
        i, textures[i] ? textures[i] : white_));
    bindings.addItem(nvrhi::BindingSetItem::Sampler(i, FindSampler(*slots[i])));
  }
  return {.bindings = device_->createBindingSet(bindings, material_layout_),
          .alpha_mode = material.alpha_mode,
          .double_sided = material.double_sided,
          .factors = factors};
}

}  // namespace moengine
