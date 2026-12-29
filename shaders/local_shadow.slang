// Shadows of point and spot lights, all in one map.

#ifndef LOCAL_SHADOW_SLANG
#define LOCAL_SHADOW_SLANG

#include "noise.slang"
#include "scene_data.slang"

struct LocalLight {
  float4 position_range;
  float4 intensity_is_spot;
  float4 direction_cos_outer;
  float cone_scale;  // 1 / (cos_inner - cos_outer)
  int first_view;    // In shadow_views. -1 without shadows.
  uint is_cube;      // Six views, towards +X, -X, +Y, -Y, +Z and -Z.
  float shadow_bias;  // In texels.
};

Texture2D<float> local_shadow_map : register(t7);

static const uint kLocalSamples = 16;
// As in local_shadows.cc.
static const float kLocalBlur = 0.01;
static const float kMinBlurTexels = 1.5;

uint CubeSide(float3 direction) {
  const float3 size = abs(direction);
  if (size.x >= size.y && size.x >= size.z) return direction.x > 0 ? 0 : 1;
  if (size.y >= size.z) return direction.y > 0 ? 2 : 3;
  return direction.z > 0 ? 4 : 5;
}

// How much of the light arrives, from 0 to 1. `normal` is that of the surface
// without its normal map, and `pixel` the place in the picture.
float LocalShadow(LocalLight light, float3 position, float3 normal,
                  float2 pixel) {
  const float3 from_light = position - light.position_range.xyz;
  if (dot(normal, from_light) >= 0) return 0;
  const ShadowView view =
      shadow_views[light.first_view +
                   (light.is_cube != 0 ? CubeSide(from_light) : 0)];
  // Away from the surface, as in shadow.slang.
  const float distance =
      mul(view.clip_from_world, float4(position, 1)).w;
  const float texel = 2 * view.half_extent * distance / view.size;
  position += normal * (light.shadow_bias * texel);
  const float4 clip = mul(view.clip_from_world, float4(position, 1));
  if (clip.w <= 0) return 1;
  const float3 center = clip.xyz / clip.w;

  // The surface goes on beside the point, and must not shadow itself there. On
  // a plane, 1 / distance changes evenly across the map, and so does depth.
  const float3 offset_from_light = position - light.position_range.xyz;
  const float plane = min(dot(normal, offset_from_light),
                          -0.01 * length(offset_from_light));
  const float2 slope =
      float2(dot(normal, view.clip_from_world[0].xyz),
             dot(normal, view.clip_from_world[1].xyz)) *
      (view.half_extent * view.half_extent * view.depth_scale / plane);

  // A texel more, because each texel also covers its surroundings.
  const float texel_size = 2 / view.size;
  const float rise =
      kRiseToCount * view.half_extent * view.depth_scale / clip.w;
  const float radius = max(kLocalBlur, 2 * kMinBlurTexels / view.size);
  const float turn = InterleavedNoise(pixel);
  float shadow = 0;
  for (uint i = 0; i < kLocalSamples; ++i) {
    const float side = radius * sqrt((i + 0.5) / kLocalSamples);
    const float2 offset = SpiralDirection(i, turn) * side;
    const float2 place = center.xy + offset;
    const float2 uv = view.atlas_offset +
                      float2(0.5 + 0.5 * place.x, 0.5 - 0.5 * place.y) *
                          view.atlas_scale;
    const float depth =
        center.z + dot(offset, slope) + (side + texel_size) * rise;
    shadow += local_shadow_map.SampleCmpLevelZero(shadow_sampler, uv,
                                                  max(depth, 0));
  }
  return 1 - shadow / kLocalSamples;
}

#endif
