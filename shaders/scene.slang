// Draws the objects and the sky. See docs/design/02-renderer.md.

#include "brdf.slang"
#include "fullscreen.slang"
#include "local_shadow.slang"
#include "scene_data.slang"
#include "shadow.slang"

static const float kSpecularLevels = 6;
static const float kDielectricF0 = 0.04;

// The structures are those of scene_renderer.cc.
StructuredBuffer<LocalLight> local_lights : register(t2);
TextureCube<float4> sky_map : register(t3);
TextureCube<float4> specular_map : register(t4);
Texture2D<float2> brdf_table : register(t5);
SamplerState linear_sampler : register(s0);

Texture2D<float4> metallic_roughness_texture : register(t1, space1);
Texture2D<float4> normal_texture : register(t2, space1);
Texture2D<float4> occlusion_texture : register(t3, space1);
Texture2D<float4> emissive_texture : register(t4, space1);
SamplerState metallic_roughness_sampler : register(s1, space1);
SamplerState normal_sampler : register(s2, space1);
SamplerState occlusion_sampler : register(s3, space1);
SamplerState emissive_sampler : register(s4, space1);

// ---- Objects -------------------------------------------------------------

struct VertexOutput {
  float4 position : SV_Position;
  // Inside the triangle, even if the middle of the pixel is not. Otherwise the
  // place could be behind the next wall, where there is no light.
  centroid float3 world_position : POSITION;
  float3 normal : NORMAL;
  float4 tangent : TANGENT;
  float4 uv : TEXCOORD0;
  float4 color : COLOR;
  nointerpolation float receives_shadows : SHADOWS;
};

[shader("vertex")]
VertexOutput SceneVs(VertexInput input) {
  const Instance instance = FindInstance(input);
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
  output.receives_shadows = instance.normal_from_object[1][3];
  return output;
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

// The light that arrives if nothing is in the way.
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
                                light.cone_scale);
    strength *= cone * cone;
  }
  if (strength <= 0) return 0;
  return light.intensity_is_spot.rgb * strength * Shade(surface, to_light);
}

float4 ShadePixel(VertexOutput input, bool is_front, bool is_masked) {
  // Derivatives have to be taken before any pixel is left out.
  const float4 base = BaseColor(input.uv, input.color);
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
  const float3 surface_normal = normal;
  if (material.has_normal_texture != 0) {
    float3 texel =
        normal_texture.Sample(normal_sampler, TextureUv(input.uv, 2)).xyz * 2 - 1;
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
      metallic_roughness_sampler, TextureUv(input.uv, 1));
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
    float3 arriving = frame.directional_lights[i].illuminance.rgb *
                      Shade(surface, frame.directional_lights[i].to_light.xyz);
    if (int(i) == frame.shadowed_light && input.receives_shadows > 0 &&
        any(arriving > 0)) {
      arriving *= DirectionalShadow(input.world_position, surface_normal,
                                    input.position.xy);
    }
    light += arriving;
  }
  for (uint i = 0; i < frame.counts.y; ++i) {
    const LocalLight local = local_lights[i];
    float3 arriving = ShadeLocalLight(surface, input.world_position, local);
    if (local.first_view >= 0 && input.receives_shadows > 0 &&
        any(arriving > 0)) {
      arriving *= LocalShadow(local, input.world_position, surface_normal,
                              input.position.xy);
    }
    light += arriving;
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
              (occlusion_texture.Sample(occlusion_sampler, TextureUv(input.uv, 3))
                   .r -
               1);
  light += ambient * frame.environment.x * occlusion;
  light += material.emissive.rgb *
           emissive_texture.Sample(emissive_sampler, TextureUv(input.uv, 4)).rgb;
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
