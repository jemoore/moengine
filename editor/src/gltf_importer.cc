#include "moengine/editor/gltf_importer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>

#include "moengine/assets/content_hash.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/original_file.h"
#include "moengine/assets/texture.h"
#include "moengine/core/math.h"
#include "moengine/editor/image.h"
#include "moengine/editor/mesh_builder.h"
#include "moengine/editor/texture_builder.h"
#include "moengine/reflect/fields.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/components.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/scene/scene_file.h"

namespace moengine {
namespace {

namespace fg = fastgltf;

constexpr std::array<std::string_view, 5> kSupportedExtensions = {
    fg::extensions::KHR_lights_punctual,
    fg::extensions::KHR_materials_emissive_strength,
    fg::extensions::KHR_materials_unlit,
    fg::extensions::KHR_mesh_quantization,
    fg::extensions::KHR_texture_transform,
};

// Vertices and indices in all meshes of a file together, counted once for each
// use, and how many of them may be zeros that are not in the file.
constexpr size_t kMostValues = 200'000'000;
constexpr size_t kMostZeros = 10'000'000;

// Those above, and others that we want to name in an error message.
constexpr fg::Extensions kParsedExtensions =
    fg::Extensions::KHR_lights_punctual |
    fg::Extensions::KHR_materials_emissive_strength |
    fg::Extensions::KHR_materials_unlit |
    fg::Extensions::KHR_mesh_quantization |
    fg::Extensions::KHR_texture_transform |
    fg::Extensions::KHR_draco_mesh_compression |
    fg::Extensions::EXT_meshopt_compression |
    fg::Extensions::KHR_texture_basisu | fg::Extensions::EXT_texture_webp;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

Vec3 ToVec3(const fg::math::nvec3& v) { return {v[0], v[1], v[2]}; }

Vec3 ClampColor(const fg::math::nvec3& color) {
  return glm::clamp(ToVec3(color), 0.0f, 1.0f);
}

std::string_view AsText(std::span<const std::byte> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// "a%20b" means "a b". Anything that is not a valid escape stays as it is.
std::string DecodePercent(std::string_view text) {
  const auto digit = [](char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string result;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 &&
        digit(text[i + 2]) >= 0) {
      result += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
      i += 2;
    } else {
      result += text[i];
    }
  }
  return result;
}

// Names to identify things by, so that references survive when the file is
// exported again. Those that are missing or repeated get their number.
template <typename Items, typename NameOf>
std::vector<std::string> UniqueNames(const Items& items, NameOf name_of) {
  std::map<std::string, int> uses;
  for (const auto& item : items) ++uses[std::string(name_of(item))];
  std::vector<std::string> result;
  std::set<std::string> taken;
  for (size_t i = 0; i < items.size(); ++i) {
    std::string name(name_of(items[i]));
    if (name.empty() || uses[name] > 1) name += std::format("#{}", i);
    while (!taken.insert(name).second) name += '#';
    result.push_back(std::move(name));
  }
  return result;
}

const auto kNameOf = [](const auto& item) -> std::string_view {
  return item.name;
};

// Images often have only a file name.
std::string_view ImageName(const fg::Image& image) {
  if (!image.name.empty()) return image.name;
  const auto* const source = std::get_if<fg::sources::URI>(&image.data);
  return source == nullptr ? "" : source->uri->path();
}

class GltfImport {
 public:
  GltfImport(ImportContext& context, const TypeRegistry& types,
             const ComponentRegistry& components, const GltfSettings& settings)
      : context_(context),
        types_(types),
        components_(components),
        settings_(settings) {}

  StatusOr<ImportResult> Run() {
    MO_RETURN_IF_ERROR(Parse());
    texture_names_ = UniqueNames(asset_.images, ImageName);
    MO_RETURN_IF_ERROR(AddMaterials());
    MO_RETURN_IF_ERROR(AddMeshes());
    MO_RETURN_IF_ERROR(AddPrefab());
    if (!asset_.skins.empty() || !asset_.animations.empty()) {
      Warn("skins and animations are not supported yet");
    }
    if (!asset_.cameras.empty()) Warn("cameras are not imported");
    return std::move(result_);
  }

 private:
  void Warn(std::string message) {
    // The same thing often happens for many meshes.
    if (std::ranges::count(result_.warnings, message) == 0) {
      result_.warnings.push_back(std::move(message));
    }
  }

  void Add(std::string key, AssetType type, std::string file) {
    result_.assets.push_back(
        {.key = std::move(key), .type = type, .file = std::move(file)});
  }

  AssetRef RefTo(std::string_view key) const {
    return {.id = context_.IdOf(key), .path = {}};
  }

  // ---- The file and its buffers -------------------------------------------

  Status Parse() {
    const auto source = std::as_bytes(std::span(context_.source()));
    auto data = fg::GltfDataBuffer::FromBytes(source.data(), source.size());
    if (data.error() != fg::Error::None) return FromError(data.error());
    fg::Parser parser(kParsedExtensions);
    auto parsed = parser.loadGltf(data.get(), /*directory=*/{});
    if (parsed.error() != fg::Error::None) return FromError(parsed.error());
    asset_ = std::move(parsed.get());

    for (const auto& extension : asset_.extensionsRequired) {
      if (std::ranges::find(kSupportedExtensions,
                            std::string_view(extension)) ==
          kSupportedExtensions.end()) {
        return Status(StatusCode::kUnimplemented,
                      std::format("the file needs {}, which is not supported",
                                  std::string_view(extension)));
      }
    }
    MO_RETURN_IF_ERROR(LoadBuffers());
    // After loading, so that the real sizes are checked. Everything below
    // relies on it: indices, ranges of accessors, and nodes without cycles.
    if (const fg::Error error = fg::validate(asset_);
        error != fg::Error::None) {
      return FromError(error);
    }
    return OkStatus();
  }

  static Status FromError(fg::Error error) {
    return Invalid(
        std::format("not a valid glTF file: {}", fg::getErrorMessage(error)));
  }

  Status LoadBuffers() {
    for (size_t i = 0; i < asset_.buffers.size(); ++i) {
      fg::Buffer& buffer = asset_.buffers[i];
      if (const auto* const source =
              std::get_if<fg::sources::URI>(&buffer.data)) {
        MO_ASSIGN_OR_RETURN(const std::string content, ReadUri(*source));
        const auto bytes = std::as_bytes(std::span(content));
        buffer.data = fg::sources::Vector{
            .bytes = std::vector<std::byte>(bytes.begin(), bytes.end())};
      }
      const auto bytes = fg::internal::getLoadedBufferBytes(buffer.data);
      if (!bytes || bytes->size() < buffer.byteLength) {
        return Invalid(
            std::format("buffer {} is shorter than it should be", i));
      }
    }
    return OkStatus();
  }

  StatusOr<std::string> ReadUri(const fg::sources::URI& source) {
    if (!source.uri->scheme().empty()) {
      return Invalid(
          std::format("cannot read \"{}\", which is not a file "
                      "beside this one",
                      source.uri->string()));
    }
    return context_.ReadDependency(DecodePercent(source.uri->path()));
  }

  // Reads all values of an accessor, converted to T.
  template <typename T>
  StatusOr<std::vector<T>> ReadAccessor(size_t index) {
    if (index >= asset_.accessors.size()) {
      return Invalid(std::format("there is no accessor {}", index));
    }
    const fg::Accessor& accessor = asset_.accessors[index];
    if (accessor.type != fg::ElementTraits<T>::type) {
      return Invalid(std::format("accessor {} has the wrong type", index));
    }
    // Many meshes can share an accessor, and one without a buffer view is all
    // zeros. So a tiny file could ask for any amount of memory.
    size_t& left =
        accessor.bufferViewIndex.has_value() ? values_left_ : zeros_left_;
    if (accessor.count > left) {
      return Status(StatusCode::kResourceExhausted,
                    "the meshes in the file have too much data");
    }
    left -= accessor.count;
    std::vector<T> values;
    values.reserve(accessor.count);
    fg::iterateAccessor<T>(asset_, accessor,
                           [&](const T& value) { values.push_back(value); });
    return values;
  }

  // ---- Textures and materials ---------------------------------------------

  StatusOr<std::string> ReadImage(const fg::Image& image) {
    if (const auto* const source = std::get_if<fg::sources::URI>(&image.data)) {
      return ReadUri(*source);
    }
    if (const auto* const source =
            std::get_if<fg::sources::BufferView>(&image.data)) {
      if (source->bufferViewIndex < asset_.bufferViews.size()) {
        const fg::BufferView& view =
            asset_.bufferViews[source->bufferViewIndex];
        if (view.bufferIndex < asset_.buffers.size()) {
          const auto bytes = fg::internal::getLoadedBufferBytes(
              asset_.buffers[view.bufferIndex].data);
          if (bytes && view.byteOffset <= bytes->size() &&
              view.byteLength <= bytes->size() - view.byteOffset) {
            return std::string(
                AsText(bytes->subspan(view.byteOffset, view.byteLength)));
          }
        }
      }
      return Invalid("its data is outside of the file");
    }
    const auto bytes = fg::internal::getLoadedBufferBytes(image.data);
    if (!bytes) return Invalid("it has no data");
    return std::string(AsText(*bytes));
  }

  // Imports the image of a texture, once for each way it is used.
  StatusOr<AssetRef> TextureFor(size_t texture_index, TextureUsage usage) {
    if (texture_index >= asset_.textures.size()) {
      return Invalid(std::format("there is no texture {}", texture_index));
    }
    const auto image_index = asset_.textures[texture_index].imageIndex;
    if (!image_index.has_value()) {
      Warn("a texture has no PNG or JPEG image and is left out");
      return AssetRef();
    }
    if (*image_index >= asset_.images.size()) {
      return Invalid(std::format("there is no image {}", *image_index));
    }
    const std::string& name = texture_names_[*image_index];
    const std::string_view suffix = usage == TextureUsage::kColor  ? "color"
                                    : usage == TextureUsage::kData ? "data"
                                                                   : "normal";
    std::string key = std::format("texture/{}.{}", name, suffix);
    AssetRef ref = RefTo(key);
    if (!imported_textures_.insert(key).second) return ref;

    const auto import = [&]() -> StatusOr<std::string> {
      MO_ASSIGN_OR_RETURN(const std::string file,
                          ReadImage(asset_.images[*image_index]));
      MO_ASSIGN_OR_RETURN(const DecodedImage image, DecodeImage(file));
      return EncodeTexture(BuildTexture(
          image, {.usage = usage, .max_size = settings_.max_texture_size}));
    };
    StatusOr<std::string> texture = import();
    if (!texture.ok()) {
      return texture.status().WithContext(std::format("image \"{}\"", name));
    }
    Add(std::move(key), AssetType::kTexture, *std::move(texture));
    return ref;
  }

  static TextureWrap ToWrap(fg::Wrap wrap) {
    switch (wrap) {
      case fg::Wrap::ClampToEdge:
        return TextureWrap::kClamp;
      case fg::Wrap::MirroredRepeat:
        return TextureWrap::kMirror;
      case fg::Wrap::Repeat:
        break;
    }
    return TextureWrap::kRepeat;
  }

  StatusOr<TextureSlot> SlotFor(const fg::TextureInfo& info,
                                TextureUsage usage) {
    TextureSlot slot;
    MO_ASSIGN_OR_RETURN(slot.texture, TextureFor(info.textureIndex, usage));
    size_t uv_set = info.texCoordIndex;
    if (info.transform) {
      const fg::TextureTransform& transform = *info.transform;
      slot.offset = {transform.uvOffset[0], transform.uvOffset[1]};
      slot.rotation = transform.rotation;
      slot.scale = {transform.uvScale[0], transform.uvScale[1]};
      uv_set = transform.texCoordIndex.value_or(uv_set);
    }
    if (uv_set > 1) {
      Warn("only two sets of texture coordinates are supported");
      uv_set = 0;
    }
    slot.uv_set = static_cast<int>(uv_set);
    const auto sampler_index = asset_.textures[info.textureIndex].samplerIndex;
    if (sampler_index.has_value()) {
      if (*sampler_index >= asset_.samplers.size()) {
        return Invalid(std::format("there is no sampler {}", *sampler_index));
      }
      const fg::Sampler& sampler = asset_.samplers[*sampler_index];
      slot.wrap_u = ToWrap(sampler.wrapS);
      slot.wrap_v = ToWrap(sampler.wrapT);
      if (sampler.magFilter == fg::Filter::Nearest) {
        slot.filter = TextureFilter::kNearest;
      }
    }
    return slot;
  }

  StatusOr<Material> ToMaterial(const fg::Material& source) {
    Material material;
    const auto clamp = [](float value) {
      return std::clamp(value, 0.0f, 1.0f);
    };
    const fg::PBRData& pbr = source.pbrData;
    const auto& base = pbr.baseColorFactor;
    material.base_color = {clamp(base[0]), clamp(base[1]), clamp(base[2]),
                           clamp(base[3])};
    material.metallic = clamp(pbr.metallicFactor);
    material.roughness = clamp(pbr.roughnessFactor);
    material.emissive = ClampColor(source.emissiveFactor);
    material.emissive_strength =
        std::clamp(source.emissiveStrength, 0.0f, 1e6f);
    material.alpha_cutoff = clamp(source.alphaCutoff);
    material.double_sided = source.doubleSided;
    material.unlit = source.unlit;
    switch (source.alphaMode) {
      case fg::AlphaMode::Opaque:
        break;
      case fg::AlphaMode::Mask:
        material.alpha_mode = AlphaMode::kMask;
        break;
      case fg::AlphaMode::Blend:
        material.alpha_mode = AlphaMode::kBlend;
        break;
    }
    if (pbr.baseColorTexture) {
      MO_ASSIGN_OR_RETURN(material.base_color_texture,
                          SlotFor(*pbr.baseColorTexture, TextureUsage::kColor));
    }
    if (pbr.metallicRoughnessTexture) {
      MO_ASSIGN_OR_RETURN(
          material.metallic_roughness_texture,
          SlotFor(*pbr.metallicRoughnessTexture, TextureUsage::kData));
    }
    if (source.normalTexture) {
      material.normal_strength = source.normalTexture->scale;
      MO_ASSIGN_OR_RETURN(
          material.normal_texture,
          SlotFor(*source.normalTexture, TextureUsage::kNormal));
    }
    if (source.occlusionTexture) {
      material.occlusion_strength = clamp(source.occlusionTexture->strength);
      MO_ASSIGN_OR_RETURN(
          material.occlusion_texture,
          SlotFor(*source.occlusionTexture, TextureUsage::kData));
    }
    if (source.emissiveTexture) {
      MO_ASSIGN_OR_RETURN(
          material.emissive_texture,
          SlotFor(*source.emissiveTexture, TextureUsage::kColor));
    }
    return material;
  }

  Status AddMaterials() {
    const std::vector<std::string> names =
        UniqueNames(asset_.materials, kNameOf);
    for (size_t i = 0; i < names.size(); ++i) {
      const auto encode = [&]() -> StatusOr<std::string> {
        MO_ASSIGN_OR_RETURN(const Material material,
                            ToMaterial(asset_.materials[i]));
        return EncodeMaterial(types_, material);
      };
      StatusOr<std::string> file = encode();
      if (!file.ok()) {
        return file.status().WithContext(
            std::format("material \"{}\"", names[i]));
      }
      std::string key = "material/" + names[i];
      materials_.push_back(RefTo(key));
      Add(std::move(key), AssetType::kMaterial, *std::move(file));
    }
    return OkStatus();
  }

  // ---- Meshes -------------------------------------------------------------

  // Nothing if the primitive has no triangles.
  StatusOr<std::optional<SourceGeometry>> ReadPrimitive(
      const fg::Primitive& primitive) {
    SourceGeometry part;
    switch (primitive.type) {
      case fg::PrimitiveType::Triangles:
        break;
      case fg::PrimitiveType::TriangleStrip:
        part.topology = Topology::kTriangleStrip;
        break;
      case fg::PrimitiveType::TriangleFan:
        part.topology = Topology::kTriangleFan;
        break;
      default:
        Warn("points and lines are left out");
        return std::optional<SourceGeometry>();
    }
    if (!primitive.targets.empty()) {
      Warn("morph targets are not supported");
    }
    for (const fg::Attribute& attribute : primitive.attributes) {
      const std::string_view name(attribute.name);
      const size_t index = attribute.accessorIndex;
      if (name == "POSITION") {
        MO_ASSIGN_OR_RETURN(part.positions, ReadAccessor<Vec3>(index));
      } else if (name == "NORMAL") {
        MO_ASSIGN_OR_RETURN(part.normals, ReadAccessor<Vec3>(index));
      } else if (name == "TANGENT") {
        MO_ASSIGN_OR_RETURN(part.tangents, ReadAccessor<Vec4>(index));
      } else if (name == "TEXCOORD_0") {
        MO_ASSIGN_OR_RETURN(part.uv[0], ReadAccessor<Vec2>(index));
      } else if (name == "TEXCOORD_1") {
        MO_ASSIGN_OR_RETURN(part.uv[1], ReadAccessor<Vec2>(index));
      } else if (name == "COLOR_0") {
        MO_ASSIGN_OR_RETURN(part.colors, ReadColors(index));
      }
    }
    if (part.positions.empty()) {
      Warn("a part of a mesh has no positions and is left out");
      return std::optional<SourceGeometry>();
    }
    if (primitive.indicesAccessor.has_value()) {
      MO_ASSIGN_OR_RETURN(part.indices,
                          ReadAccessor<uint32_t>(*primitive.indicesAccessor));
    }
    return std::optional(std::move(part));
  }

  StatusOr<std::vector<Vec4>> ReadColors(size_t index) {
    if (index < asset_.accessors.size() &&
        asset_.accessors[index].type == fg::AccessorType::Vec3) {
      MO_ASSIGN_OR_RETURN(const std::vector<Vec3> rgb,
                          ReadAccessor<Vec3>(index));
      std::vector<Vec4> result;
      result.reserve(rgb.size());
      for (const Vec3& color : rgb) result.emplace_back(color, 1.0f);
      return result;
    }
    return ReadAccessor<Vec4>(index);
  }

  StatusOr<MeshRenderer> AddMesh(const fg::Mesh& source, std::string key) {
    MeshRenderer renderer;
    std::vector<SourceGeometry> parts;
    std::map<std::optional<size_t>, uint32_t> slots;  // By material.
    for (const fg::Primitive& primitive : source.primitives) {
      MO_ASSIGN_OR_RETURN(std::optional<SourceGeometry> part,
                          ReadPrimitive(primitive));
      if (!part) continue;
      std::optional<size_t> material;
      if (primitive.materialIndex.has_value()) {
        material = *primitive.materialIndex;
        if (*material >= materials_.size()) {
          return Invalid(std::format("there is no material {}", *material));
        }
      }
      const auto [slot, is_new] =
          slots.emplace(material, static_cast<uint32_t>(slots.size()));
      if (is_new) {
        renderer.materials.push_back(material ? materials_[*material]
                                              : AssetRef());
      }
      part->material_slot = slot->second;
      parts.push_back(*std::move(part));
    }
    MO_ASSIGN_OR_RETURN(const Mesh mesh, BuildMesh(parts));
    if (mesh.submeshes.empty()) {
      Warn("a mesh without triangles is left out");
      return renderer;
    }
    renderer.mesh = RefTo(key);
    Add(std::move(key), AssetType::kMesh, EncodeMesh(mesh));
    return renderer;
  }

  Status AddMeshes() {
    const std::vector<std::string> names = UniqueNames(asset_.meshes, kNameOf);
    for (size_t i = 0; i < names.size(); ++i) {
      StatusOr<MeshRenderer> renderer =
          AddMesh(asset_.meshes[i], "mesh/" + names[i]);
      if (!renderer.ok()) {
        return renderer.status().WithContext(
            std::format("mesh \"{}\"", names[i]));
      }
      meshes_.push_back(*std::move(renderer));
    }
    return OkStatus();
  }

  // ---- Nodes --------------------------------------------------------------

  std::vector<size_t> RootNodes() const {
    if (!asset_.scenes.empty()) {
      const size_t scene = asset_.defaultScene.value_or(0);
      if (scene < asset_.scenes.size()) {
        const auto& roots = asset_.scenes[scene].nodeIndices;
        return {roots.begin(), roots.end()};
      }
    }
    std::vector<bool> is_child(asset_.nodes.size());
    for (const fg::Node& node : asset_.nodes) {
      for (const size_t child : node.children) is_child[child] = true;
    }
    std::vector<size_t> roots;
    for (size_t i = 0; i < is_child.size(); ++i) {
      if (!is_child[i]) roots.push_back(i);
    }
    return roots;
  }

  Transform ToTransform(const fg::Node& node) {
    if (const auto* const trs = std::get_if<fg::TRS>(&node.transform)) {
      const Quat rotation(trs->rotation[3], trs->rotation[0], trs->rotation[1],
                          trs->rotation[2]);
      const float length = glm::length(rotation);
      return {.position = ToVec3(trs->translation),
              .rotation = std::isfinite(length) && length > 1e-6f
                              ? rotation / length
                              : glm::identity<Quat>(),
              .scale = ToVec3(trs->scale)};
    }
    const auto& source = std::get<fg::math::nmat4x4>(node.transform);
    Mat4 matrix;
    for (int column = 0; column < 4; ++column) {
      for (int row = 0; row < 4; ++row) {
        matrix[column][row] =
            source[static_cast<size_t>(column)][static_cast<size_t>(row)];
      }
    }
    const std::optional<Trs> trs = DecomposeTrs(matrix);
    if (!trs) {
      Warn("the matrix of a node has shear or no size and is ignored");
      return {};
    }
    return {.position = trs->position,
            .rotation = trs->rotation,
            .scale = trs->scale};
  }

  static void AddLight(const fg::Light& light, Scene& scene, Entity entity) {
    const Vec3 color = ClampColor(light.color);
    const float intensity =
        std::clamp(light.intensity, 0.0f, kMaxLightIntensity);
    // glTF lights reach infinitely far by default, but lighting everything with
    // every light is too slow. This is where less than 0.01 lux are left.
    const float range = std::clamp(
        light.range.has_value() ? *light.range : std::sqrt(intensity / 0.01f),
        0.001f, kMaxLightRange);
    switch (light.type) {
      case fg::LightType::Directional:
        scene.Set(entity,
                  DirectionalLight{.color = color, .intensity = intensity});
        break;
      case fg::LightType::Point:
        scene.Set(
            entity,
            PointLight{.color = color, .intensity = intensity, .range = range});
        break;
      case fg::LightType::Spot: {
        constexpr float kHalfPi = glm::half_pi<float>();
        const float outer = std::clamp(
            light.outerConeAngle.value_or(kHalfPi / 2), 0.0f, kHalfPi);
        scene.Set(entity,
                  SpotLight{.color = color,
                            .intensity = intensity,
                            .range = range,
                            .inner_angle = std::clamp(
                                light.innerConeAngle.value_or(0), 0.0f, outer),
                            .outer_angle = outer});
        break;
      }
    }
  }

  Status AddNode(size_t index, const std::string& unique_name, Scene& scene,
                 Entity parent, Entity& entity) {
    const fg::Node& node = asset_.nodes[index];
    std::string name(node.name);
    if (name.empty()) name = std::format("Node {}", index);
    // The same whenever the file is imported, for overrides in scenes.
    const EntityId id(Uuid(HashContent("node/" + unique_name).bytes));
    MO_ASSIGN_OR_RETURN(entity, scene.CreateWithId(id, name, parent));
    scene.Set(entity, ToTransform(node));
    if (node.meshIndex.has_value()) {
      if (*node.meshIndex >= meshes_.size()) {
        return Invalid(std::format("there is no mesh {}", *node.meshIndex));
      }
      const MeshRenderer& renderer = meshes_[*node.meshIndex];
      if (!renderer.mesh.id.is_nil()) scene.Set(entity, renderer);
    }
    if (settings_.lights && node.lightIndex.has_value()) {
      if (*node.lightIndex >= asset_.lights.size()) {
        return Invalid(std::format("there is no light {}", *node.lightIndex));
      }
      AddLight(asset_.lights[*node.lightIndex], scene, entity);
    }
    return OkStatus();
  }

  Status AddPrefab() {
    if (asset_.nodes.size() >= kMaxPrefabEntities) {
      return Status(StatusCode::kResourceExhausted,
                    std::format("more than {} nodes", kMaxPrefabEntities - 1));
    }
    const std::vector<std::string> names = UniqueNames(asset_.nodes, kNameOf);
    Scene scene(components_);
    const std::string_view path = context_.path();
    const std::string_view file = path.substr(path.rfind('/') + 1);
    MO_ASSIGN_OR_RETURN(
        const Entity root,
        scene.CreateWithId(EntityId(Uuid(HashContent("root").bytes)),
                           file.substr(0, file.rfind('.'))));
    scene.Set(root, Transform{.scale = Vec3(settings_.scale)});

    struct Pending {
      size_t node;
      Entity parent;
    };
    std::vector<Pending> pending;
    const auto push = [&](const auto& nodes, Entity parent) {
      // In reverse, because the last one is taken first.
      for (size_t i = nodes.size(); i > 0; --i) {
        pending.push_back({nodes[i - 1], parent});
      }
    };
    push(RootNodes(), root);
    while (!pending.empty()) {
      const Pending next = pending.back();
      pending.pop_back();
      Entity entity = kNullEntity;
      MO_RETURN_IF_ERROR(
          AddNode(next.node, names[next.node], scene, next.parent, entity)
              .WithContext(std::format("node \"{}\"", names[next.node])));
      push(asset_.nodes[next.node].children, entity);
    }
    MO_ASSIGN_OR_RETURN(const std::string text, WritePrefab(scene));
    Add("", AssetType::kPrefab, EncodeOriginalFile(AssetType::kPrefab, text));
    return OkStatus();
  }

  ImportContext& context_;
  const TypeRegistry& types_;
  const ComponentRegistry& components_;
  const GltfSettings& settings_;

  fg::Asset asset_;
  size_t values_left_ = kMostValues;
  size_t zeros_left_ = kMostZeros;
  std::vector<std::string> texture_names_;  // By image.
  std::set<std::string> imported_textures_;
  std::vector<AssetRef> materials_;
  std::vector<MeshRenderer> meshes_;  // What a node with the mesh gets.
  ImportResult result_;
};

}  // namespace

GltfImporter::GltfImporter() {
  RegisterMaterialTypes(types_);
  types_.Struct<GltfSettings>("GltfSettings")
      .Field("scale", &GltfSettings::scale)
      .Doc("Of the whole prefab. 0.01 if the file is in centimeters.")
      .Range(0.0001, 10000)
      .Field("lights", &GltfSettings::lights)
      .Doc("Whether to import lights.")
      .Field("max_texture_size", &GltfSettings::max_texture_size)
      .Range(1, kMaxTextureSize)
      .Unit("pixels");
  RegisterRendererComponents(components_);
}

const StructInfo* GltfImporter::settings_type() const {
  return types_.Find<GltfSettings>();
}

StatusOr<ImportResult> GltfImporter::Import(ImportContext& context) const {
  GltfSettings settings;
  MO_RETURN_IF_ERROR(
      SetFields(*types_.Find<GltfSettings>(), context.settings(), &settings)
          .WithContext("settings"));
  return GltfImport(context, types_, components_, settings).Run();
}

}  // namespace moengine
