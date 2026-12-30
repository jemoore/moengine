// What the passes that draw objects have in common. The structures are those of
// scene_renderer.cc and gpu_assets.cc.

#ifndef SCENE_DATA_SLANG
#define SCENE_DATA_SLANG

static const uint kMaxDirectionalLights = 4;
static const uint kShadowCascades = 4;

// As in light_clusters.h.
static const uint3 kClusters = uint3(16, 9, 24);
static const float kFirstSlice = 0.5;
static const float kLastSlice = 500;

struct DirectionalLight {
  float4 to_light;     // xyz
  float4 illuminance;  // rgb
};

struct ShadowCascade {
  float4x4 clip_from_world;
  float blend_start;
  float end;
  float texel_size;
  float depth_range;
};

struct Frame {
  float4x4 clip_from_world;
  float4x4 world_from_view;
  float4x4 clip_from_view;
  float4 view_scale;   // xy: tangent of half the field of view, or 0.
  float4 environment;  // Intensity, sine and cosine of the rotation, exposure.
  float4 diffuse[9];   // rgb
  DirectionalLight directional_lights[kMaxDirectionalLights];
  // Directional lights, local lights, 1 if orthographic, and how many words each
  // cluster has.
  uint4 counts;
  ShadowCascade cascades[kShadowCascades];
  int shadowed_light;  // In directional_lights. -1 for none.
  float light_radius;  // Tangent of half the angle that the light covers.
  float shadow_bias;   // In texels.
  uint occlusion_scale;  // Pixels for each texel, to each side. 0 for none.
  // How far depth may be from that of a surface to belong to it: a share of the
  // depth, and a fixed number.
  float2 occlusion_tolerance;
  float2 first_sample;  // From the middle of a pixel to its first sample.
  float2 pixel_size;    // In clip space.
  float2 unused;
};

// What a light sees. The cascades come first, then the views of local lights.
struct ShadowView {
  float4x4 clip_from_world;
  // The rest is for local lights only. See LocalShadowView in local_shadows.h.
  float2 atlas_offset;  // In texture coordinates.
  float atlas_scale;
  float size;
  float half_extent;
  float depth_scale;
  float2 unused;
};

struct Instance {
  float4x4 world_from_object;
  // 3x3. The last column is the winding, 1 or -1, 1 to receive shadows, and the
  // number of the object in the scene.
  float4x4 normal_from_object;
};

struct TextureTransform {
  float4 rows[2];  // xyz: a row of the matrix. w of the first: UV set.
};

// What an object can override.
struct MaterialFactors {
  float4 base_color;
  float4 emissive;  // rgb, and the strength.
  float metallic;
  float roughness;
  float normal_strength;
  float occlusion_strength;
  float alpha_cutoff;
  // Not a float3, which would start at the next multiple of 16 bytes.
  float unused0;
  float unused1;
  float unused2;
};

struct Material {
  MaterialFactors factors;
  uint has_normal_texture;
  uint is_unlit;
  uint is_blended;
  uint unused;
  TextureTransform transforms[5];
};

struct DrawPush {
  uint first_instance;
  uint shadow_view;  // Only when drawing shadow maps.
};
[[vk::push_constant]] ConstantBuffer<DrawPush> draw;
ConstantBuffer<Frame> frame : register(b1);
StructuredBuffer<Instance> instances : register(t0);
// For each draw one after the other: which instance to draw, and its place in
// material_overrides plus 1, or 0 to use the material as it is.
StructuredBuffer<uint2> instance_ids : register(t1);
StructuredBuffer<ShadowView> shadow_views : register(t8);
StructuredBuffer<MaterialFactors> material_overrides : register(t12);
// 1 where the depth to compare is less than the stored one, so in shadow.
SamplerComparisonState shadow_sampler : register(s1);

ConstantBuffer<Material> material : register(b0, space1);
Texture2D<float4> base_color_texture : register(t0, space1);
SamplerState base_color_sampler : register(s0, space1);

struct VertexInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float4 tangent : TANGENT;
  float4 uv : TEXCOORD0;  // Both sets.
  float4 color : COLOR;
  uint instance : SV_VulkanInstanceID;
};

uint2 FindIds(VertexInput input) {
  return instance_ids[draw.first_instance + input.instance];
}

// `place` is the second of the ids.
MaterialFactors FindFactors(uint place) {
  if (place == 0) return material.factors;
  return material_overrides[place - 1];
}

// `uv` holds both sets. `slot` is the texture's number.
float2 TextureUv(float4 uv, uint slot) {
  const TextureTransform transform = material.transforms[slot];
  const float3 chosen =
      float3(transform.rows[0].w > 0.5 ? uv.zw : uv.xy, 1);
  return float2(dot(transform.rows[0].xyz, chosen),
                dot(transform.rows[1].xyz, chosen));
}

float4 BaseColor(MaterialFactors factors, float4 uv, float4 vertex_color) {
  return factors.base_color * vertex_color *
         base_color_texture.Sample(base_color_sampler, TextureUv(uv, 0));
}

#endif
