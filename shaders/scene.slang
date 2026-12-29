// Draws the objects and the sky. See docs/design/02-renderer.md.

#include "brdf.slang"
#include "fullscreen.slang"

static const uint kMaxDirectionalLights = 4;
static const float kSpecularLevels = 6;
static const float kDielectricF0 = 0.04;

// The structures below are those of scene_renderer.cc and gpu_assets.cc.

struct DirectionalLight {
  float4 to_light;     // xyz
  float4 illuminance;  // rgb
};

struct Frame {
  float4x4 clip_from_world;
  float4x4 world_from_view;
  float4 view_scale;   // xy: tangent of half the field of view, or 0.
  float4 environment;  // Intensity, sine and cosine of the rotation, exposure.
  float4 diffuse[9];   // rgb
  DirectionalLight directional_lights[kMaxDirectionalLights];
  uint4 counts;  // Directional lights, local lights, 1 if orthographic.
};

struct Instance {
  float4x4 world_from_object;
  float4x4 normal_from_object;  // 3x3. The last column is the winding, 1 or -1.
};

struct LocalLight {
  float4 position_range;
  float4 intensity_is_spot;
  float4 direction_cos_outer;
  float4 spot_scale;  // x: 1 / (cos_inner - cos_outer)
};

struct TextureTransform {
  float4 rows[2];  // xyz: a row of the matrix. w of the first: UV set.
};

struct Material {
  float4 base_color;
  float4 emissive;  // rgb
  float metallic;
  float roughness;
  float normal_strength;
  float occlusion_strength;
  float alpha_cutoff;
  uint has_normal_texture;
  uint is_unlit;
  uint is_blended;
  TextureTransform transforms[5];
};

struct DrawPush {
  uint first_instance;
};
[[vk::push_constant]] ConstantBuffer<DrawPush> draw;
ConstantBuffer<Frame> frame : register(b1);
StructuredBuffer<Instance> instances : register(t0);
StructuredBuffer<LocalLight> local_lights : register(t1);
TextureCube<float4> sky_map : register(t2);
TextureCube<float4> specular_map : register(t3);
Texture2D<float2> brdf_table : register(t4);
SamplerState linear_sampler : register(s0);

ConstantBuffer<Material> material : register(b0, space1);
Texture2D<float4> base_color_texture : register(t0, space1);
Texture2D<float4> metallic_roughness_texture : register(t1, space1);
Texture2D<float4> normal_texture : register(t2, space1);
Texture2D<float4> occlusion_texture : register(t3, space1);
Texture2D<float4> emissive_texture : register(t4, space1);
SamplerState base_color_sampler : register(s0, space1);
SamplerState metallic_roughness_sampler : register(s1, space1);
SamplerState normal_sampler : register(s2, space1);
SamplerState occlusion_sampler : register(s3, space1);
SamplerState emissive_sampler : register(s4, space1);

// ---- Objects -------------------------------------------------------------

struct VertexInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float4 tangent : TANGENT;
  float4 uv : TEXCOORD0;  // Both sets.
  float4 color : COLOR;
  uint instance : SV_VulkanInstanceID;
};

struct VertexOutput {
  float4 position : SV_Position;
  float3 world_position : POSITION;
  float3 normal : NORMAL;
  float4 tangent : TANGENT;
  float4 uv : TEXCOORD0;
  float4 color : COLOR;
};

[shader("vertex")]
VertexOutput SceneVs(VertexInput input) {
  const Instance instance = instances[draw.first_instance + input.instance];
  const float4 world =
      mul(instance.world_from_object, float4(input.position, 1));
  const float winding = instance.normal_from_object[0][3];
  VertexOutput output;
  output.position = mul(frame.clip_from_world, world);
  output.world_position = world.xyz;
  output.normal = mul((float3x3)instance.normal_from_object, input.normal);
  output.tangent =
      float4(mul((float3x3)instance.world_from_object, input.tangent.xyz),
             input.tangent.w * winding);
  output.uv = input.uv;
  output.color = input.color;
  return output;
}

float2 TextureUv(VertexOutput input, uint slot) {
  const TextureTransform transform = material.transforms[slot];
  const float3 uv =
      float3(transform.rows[0].w > 0.5 ? input.uv.zw : input.uv.xy, 1);
  return float2(dot(transform.rows[0].xyz, uv), dot(transform.rows[1].xyz, uv));
}

float3 SafeNormalize(float3 v, float3 fallback) {
  const float length2 = dot(v, v);
  return length2 > 1e-30 ? v / sqrt(length2) : fallback;
}

// Light from the environment is stored without its rotation.
float3 EnvironmentDirection(float3 d) {
  const float sine = frame.environment.y;
  const float cosine = frame.environment.z;
  return float3(cosine * d.x - sine * d.z, d.y, sine * d.x + cosine * d.z);
}

// DiffuseLight in environment_map.h.
float3 DiffuseEnvironment(float3 n) {
  const float3 light =
      frame.diffuse[0].rgb + frame.diffuse[1].rgb * n.y +
      frame.diffuse[2].rgb * n.z + frame.diffuse[3].rgb * n.x +
      frame.diffuse[4].rgb * (n.x * n.y) + frame.diffuse[5].rgb * (n.y * n.z) +
      frame.diffuse[6].rgb * (3 * n.z * n.z - 1) +
      frame.diffuse[7].rgb * (n.x * n.z) +
      frame.diffuse[8].rgb * (n.x * n.x - n.y * n.y);
  return max(light, 0);
}

struct Surface {
  float3 normal;
  float3 to_eye;
  float n_dot_v;
  float alpha;
  float3 base_color;
  float metallic;
  // EnergyCompensation for the two materials that `metallic` mixes.
  float3 dielectric_compensation;
  float3 metal_compensation;
};

// Shades a dielectric, which reflects 4% and shows its color diffusely, and a
// metal, which reflects its color, and mixes the results. Mixing the properties
// instead would lose light.
float3 Shade(Surface surface, float3 to_light) {
  const float n_dot_l = dot(surface.normal, to_light);
  if (n_dot_l <= 0) return 0;
  const float3 h = normalize(to_light + surface.to_eye);
  const float n_dot_h = saturate(dot(surface.normal, h));
  const float v_dot_h = saturate(dot(surface.to_eye, h));
  const float specular =
      DistributionGgx(n_dot_h, surface.alpha) *
      VisibilitySmith(surface.n_dot_v, n_dot_l, surface.alpha);
  const float3 dielectric_fresnel = Fresnel(kDielectricF0, v_dot_h);
  const float3 dielectric =
      surface.base_color / kPi * (1 - dielectric_fresnel) +
      specular * dielectric_fresnel * surface.dielectric_compensation;
  const float3 metal = specular * Fresnel(surface.base_color, v_dot_h) *
                       surface.metal_compensation;
  return lerp(dielectric, metal, surface.metallic) * n_dot_l;
}

float3 ShadeLocalLight(Surface surface, float3 position, LocalLight light) {
  const float3 offset = light.position_range.xyz - position;
  const float distance2 = max(dot(offset, offset), 1e-4);
  const float3 to_light = offset / sqrt(distance2);
  const float range = light.position_range.w;
  const float ratio2 = distance2 / (range * range);
  const float window = saturate(1 - ratio2 * ratio2);
  float strength = window * window / distance2;
  if (light.intensity_is_spot.w > 0) {
    const float cosine = dot(light.direction_cos_outer.xyz, -to_light);
    const float cone = saturate((cosine - light.direction_cos_outer.w) *
                                light.spot_scale.x);
    strength *= cone * cone;
  }
  if (strength <= 0) return 0;
  return light.intensity_is_spot.rgb * strength * Shade(surface, to_light);
}

float4 ShadePixel(VertexOutput input, bool is_front, bool is_masked) {
  // Derivatives have to be taken before any pixel is left out.
  const float4 base = material.base_color * input.color *
                      base_color_texture.Sample(base_color_sampler,
                                                TextureUv(input, 0));
  if (is_masked && base.a < material.alpha_cutoff) discard;
  const float alpha = material.is_blended != 0 ? base.a : 1;
  if (material.is_unlit != 0) return float4(base.rgb * alpha, alpha);

  const float3 to_eye =
      frame.counts.z != 0
          ? mul((float3x3)frame.world_from_view, float3(0, 0, 1))
          : SafeNormalize(mul(frame.world_from_view, float4(0, 0, 0, 1)).xyz -
                              input.world_position,
                          float3(0, 1, 0));
  const float side = is_front ? 1 : -1;
  float3 normal = SafeNormalize(input.normal, to_eye) * side;
  if (material.has_normal_texture != 0) {
    float3 texel =
        normal_texture.Sample(normal_sampler, TextureUv(input, 2)).xyz * 2 - 1;
    texel.xy *= material.normal_strength;
    const float3 tangent =
        input.tangent.xyz - normal * dot(normal, input.tangent.xyz);
    const float3 t = SafeNormalize(tangent, 0);
    // `normal` is already turned to the viewer, which would turn this as well.
    const float3 b = cross(normal * side, t) * input.tangent.w;
    normal = SafeNormalize((t * texel.x + b * texel.y) * side +
                               normal * texel.z,
                           normal);
  }

  const float4 metallic_roughness = metallic_roughness_texture.Sample(
      metallic_roughness_sampler, TextureUv(input, 1));
  const float metallic = saturate(material.metallic * metallic_roughness.b);
  const float roughness =
      clamp(material.roughness * metallic_roughness.g, kMinRoughness, 1);

  // Where normals change quickly, each pixel covers many directions. Without
  // this, highlights would flicker. Tokuyoshi and Kaplanyan 2019.
  const float3 dx = ddx(normal);
  const float3 dy = ddy(normal);
  const float spread = min(0.5 * (dot(dx, dx) + dot(dy, dy)), 0.18);
  Surface surface;
  surface.normal = normal;
  surface.to_eye = to_eye;
  surface.n_dot_v = clamp(dot(normal, to_eye), 1e-3, 1);
  surface.alpha =
      sqrt(saturate(roughness * roughness * roughness * roughness + spread));
  surface.base_color = base.rgb;
  surface.metallic = metallic;
  const float filtered_roughness = sqrt(surface.alpha);
  const float2 table = brdf_table.SampleLevel(
      linear_sampler, float2(surface.n_dot_v, filtered_roughness), 0);
  surface.dielectric_compensation = EnergyCompensation(kDielectricF0, table);
  surface.metal_compensation = EnergyCompensation(base.rgb, table);

  float3 light = 0;
  for (uint i = 0; i < frame.counts.x; ++i) {
    light += frame.directional_lights[i].illuminance.rgb *
             Shade(surface, frame.directional_lights[i].to_light.xyz);
  }
  for (uint i = 0; i < frame.counts.y; ++i) {
    light += ShadeLocalLight(surface, input.world_position, local_lights[i]);
  }

  // The same with light from all around.
  const float3 mirrored = EnvironmentDirection(reflect(-to_eye, normal));
  const float3 reflection =
      specular_map
          .SampleLevel(linear_sampler, mirrored,
                       filtered_roughness * (kSpecularLevels - 1))
          .rgb;
  const float3 dielectric_share =
      (kDielectricF0 * table.x + table.y) * surface.dielectric_compensation;
  const float3 metal_share =
      (base.rgb * table.x + table.y) * surface.metal_compensation;
  const float3 ambient =
      lerp(DiffuseEnvironment(EnvironmentDirection(normal)) * base.rgb *
                   (1 - dielectric_share) +
               reflection * dielectric_share,
           reflection * metal_share, metallic);
  const float occlusion =
      1 + material.occlusion_strength *
              (occlusion_texture.Sample(occlusion_sampler, TextureUv(input, 3))
                   .r -
               1);
  light += ambient * frame.environment.x * occlusion;
  light += material.emissive.rgb *
           emissive_texture.Sample(emissive_sampler, TextureUv(input, 4)).rgb;
  // More would be infinite in the target, and spoil its neighbors.
  light = min(light * frame.environment.w, 65000);
  return float4(light * alpha, alpha);
}

[shader("fragment")]
float4 ScenePs(VertexOutput input, bool is_front : SV_IsFrontFace)
    : SV_Target {
  return ShadePixel(input, is_front, false);
}

[shader("fragment")]
float4 SceneMaskedPs(VertexOutput input, bool is_front : SV_IsFrontFace)
    : SV_Target {
  return ShadePixel(input, is_front, true);
}

// ---- Sky -----------------------------------------------------------------

struct SkyOutput {
  float4 position : SV_Position;
  float3 direction : DIRECTION;
};

[shader("vertex")]
SkyOutput SkyVs(uint vertex : SV_VertexID) {
  SkyOutput output;
  output.position = FullscreenPosition(vertex);
  output.direction =
      mul((float3x3)frame.world_from_view,
          float3(output.position.xy * frame.view_scale.xy, -1));
  return output;
}

[shader("fragment")]
float4 SkyPs(SkyOutput input) : SV_Target {
  const float3 light =
      sky_map.Sample(linear_sampler, EnvironmentDirection(input.direction))
          .rgb *
      (frame.environment.x * frame.environment.w);
  return float4(min(light, 65000), 1);
}
