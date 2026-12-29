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

// As in scene.slang.
struct TextureTransform {
  Vec4 rows[2];
};
struct MaterialConstants {
  Vec4 base_color;
  Vec4 emissive;
  float metallic;
  float roughness;
  float normal_strength;
  float occlusion_strength;
  float alpha_cutoff;
  uint32_t has_normal_texture;
  uint32_t is_unlit;
  uint32_t is_blended;
  TextureTransform transforms[kTextureSlots];
};
static_assert(sizeof(MaterialConstants) == 64 + kTextureSlots * 32);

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
  mesh.submeshes = {{.index_count = static_cast<uint32_t>(mesh.indices.size()),
                     .bounds = {.min = Vec3(-0.5f), .max = Vec3(0.5f)}}};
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

}  // namespace

GpuAssets::GpuAssets(nvrhi::IDevice* device, Renderer::AssetLoader load,
                     Logger& logger)
    : device_(device), load_(std::move(load)), logger_(logger) {
  RegisterMaterialTypes(types_);
  auto desc = nvrhi::BindingLayoutDesc()
                  .setVisibility(nvrhi::ShaderType::Pixel)
                  .setRegisterSpaceAndDescriptorSet(1)
                  .addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    desc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(i));
    desc.addItem(nvrhi::BindingLayoutItem::Sampler(i));
  }
  material_layout_ = device_->createBindingLayout(desc);
}

template <typename T>
GpuAssets::Slot& GpuAssets::FindSlot(const AssetId& id, Slots& slots,
                                     std::vector<T>& items) {
  const auto [it, is_new] =
      slots.try_emplace(id, Slot{.index = static_cast<uint32_t>(items.size())});
  if (is_new) items.emplace_back();
  return it->second;
}

void GpuAssets::Report(const AssetId& id, std::string_view kind,
                       const Status& status) {
  logger_.Error("renderer", "Cannot load an asset",
                {{"type", std::string(kind)},
                 {"asset", id.ToString()},
                 {"reason", status.message()}});
}

StatusOr<Mesh> GpuAssets::LoadMesh(const AssetId& id) const {
  MO_ASSIGN_OR_RETURN(const std::string file, load_(id));
  return DecodeMesh(file);
}

StatusOr<Material> GpuAssets::LoadMaterial(const AssetId& id) const {
  MO_ASSIGN_OR_RETURN(const std::string file, load_(id));
  return DecodeMaterial(types_, file);
}

DrawMesh GpuAssets::FindMesh(const AssetId& id) {
  Slot& slot = FindSlot(id, mesh_slots_, meshes_);
  if (slot.outdated) {
    StatusOr<Mesh> mesh = LoadMesh(id);
    if (!mesh.ok()) {
      Report(id, "mesh", mesh.status());
      mesh = UnitCube();
    }
    meshes_[slot.index] = Upload(*mesh);
    slot.outdated = false;
  }
  return {.index = slot.index, .submeshes = meshes_[slot.index].submeshes};
}

DrawMaterial GpuAssets::FindMaterial(const AssetId& id) {
  Slot& slot = FindSlot(id, material_slots_, materials_);
  if (slot.outdated) {
    Material material;
    if (id.is_nil()) {
      material.base_color = {.r = 0.5f, .g = 0.5f, .b = 0.5f};
    } else if (StatusOr<Material> loaded = LoadMaterial(id); loaded.ok()) {
      material = *std::move(loaded);
    } else {
      Report(id, "material", loaded.status());
      material.base_color = {.r = 1, .g = 0, .b = 1};
      material.unlit = true;
    }
    materials_[slot.index] = Upload(material);
    slot.outdated = false;
  }
  return {.index = slot.index,
          .alpha_mode = materials_[slot.index].alpha_mode,
          .double_sided = materials_[slot.index].double_sided};
}

nvrhi::TextureHandle GpuAssets::FindTexture(const AssetId& id) {
  const auto it = textures_.find(id);
  if (it != textures_.end()) return it->second;
  const StatusOr<Texture> texture = [&]() -> StatusOr<Texture> {
    MO_ASSIGN_OR_RETURN(const std::string file, load_(id));
    return DecodeTexture(file);
  }();
  if (!texture.ok()) Report(id, "texture", texture.status());
  return textures_[id] = texture.ok() ? Upload(*texture) : nullptr;
}

const GpuEnvironment& GpuAssets::FindEnvironment(const AssetId& id) {
  if (has_environment_ && environment_id_ == id) return environment_;
  has_environment_ = false;
  environment_ = LoadEnvironment(id);
  environment_id_ = id;
  has_environment_ = true;
  return environment_;
}

GpuEnvironment GpuAssets::LoadEnvironment(const AssetId& id) {
  if (!id.is_nil()) {
    const StatusOr<EnvironmentMap> map = [&]() -> StatusOr<EnvironmentMap> {
      MO_ASSIGN_OR_RETURN(const std::string file, load_(id));
      return DecodeEnvironmentMap(file);
    }();
    if (map.ok()) return Upload(*map);
    Report(id, "environment", map.status());
  }
  return Upload(NeutralEnvironment());
}

void GpuAssets::Reload(std::span<const AssetId> ids) {
  bool textures_changed = false;
  for (const AssetId& id : ids) {
    if (const auto it = mesh_slots_.find(id); it != mesh_slots_.end()) {
      it->second.outdated = true;
    }
    if (const auto it = material_slots_.find(id); it != material_slots_.end()) {
      it->second.outdated = true;
    }
    textures_changed |= textures_.erase(id) > 0;
    if (id == environment_id_) has_environment_ = false;
  }
  if (textures_changed) {  // Any material may use them.
    for (auto& [id, slot] : material_slots_) slot.outdated = true;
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
  if (!white_) {
    const auto pixel = [&](char green) {
      return Upload(Texture{.format = TextureFormat::kRgba8,
                            .width = 1,
                            .height = 1,
                            .mips = {{'\xff', green, '\xff', '\xff'}}});
    };
    white_ = pixel('\xff');
    magenta_ = pixel('\0');
  }
  const std::array<const TextureSlot*, kTextureSlots> slots = {
      &material.base_color_texture, &material.metallic_roughness_texture,
      &material.normal_texture, &material.occlusion_texture,
      &material.emissive_texture};
  std::array<nvrhi::TextureHandle, kTextureSlots> textures;
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    const AssetId& id = slots[i]->texture.id;
    if (!id.is_nil()) textures[i] = FindTexture(id);
  }
  const bool has_normal_texture = textures[2] != nullptr;
  if (!textures[0] && !slots[0]->texture.id.is_nil()) textures[0] = magenta_;

  const Color& color = material.base_color;
  MaterialConstants constants{
      .base_color = Vec4(color.r, color.g, color.b, color.a),
      .emissive = Vec4(material.emissive * material.emissive_strength, 0),
      .metallic = material.metallic,
      .roughness = material.roughness,
      .normal_strength = material.normal_strength,
      .occlusion_strength = material.occlusion_strength,
      .alpha_cutoff = material.alpha_cutoff,
      .has_normal_texture = has_normal_texture ? 1u : 0u,
      .is_unlit = material.unlit ? 1u : 0u,
      .is_blended = material.alpha_mode == AlphaMode::kBlend ? 1u : 0u,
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

  auto bindings = nvrhi::BindingSetDesc().addItem(
      nvrhi::BindingSetItem::ConstantBuffer(0, buffer));
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    bindings.addItem(nvrhi::BindingSetItem::Texture_SRV(
        i, textures[i] ? textures[i] : white_));
    bindings.addItem(nvrhi::BindingSetItem::Sampler(i, FindSampler(*slots[i])));
  }
  return {.bindings = device_->createBindingSet(bindings, material_layout_),
          .alpha_mode = material.alpha_mode,
          .double_sided = material.double_sided};
}

}  // namespace moengine
