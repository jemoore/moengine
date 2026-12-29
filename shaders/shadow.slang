// Soft shadows of the directional light. See docs/design/02-renderer.md.
//
// Fernando 2005, "Percentage-Closer Soft Shadows": the farther something is
// from its shadow, the wider the shadow's edge.

#include "scene_data.slang"

// Depth is 1 close to the light.
Texture2DArray<float> shadow_map : register(t6);
// 1 where the depth to compare is less than the stored one, so in shadow.
SamplerComparisonState shadow_sampler : register(s1);

static const uint kBlockerSamples = 16;
static const uint kFilterSamples = 32;
static const float kMaxShadowBlur = 64;  // As in shadow_cascades.h.
// Things farther away than this, in meters, may cast a shadow that is not as
// soft as it should be.
static const float kSoftDistance = 100;

// Fixed noise from 0 to 1 that differs between neighbors. Jimenez 2014, "Next
// Generation Post Processing in Call of Duty: Advanced Warfare".
float InterleavedNoise(float2 pixel) {
  return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// Points that fill a disk evenly if their radius is sqrt((i + 0.5) / count).
float2 SpiralDirection(uint i, float turn) {
  const float angle = 2.39996323 * i + 6.2831853 * turn;
  return float2(cos(angle), sin(angle));
}

// The depth of a surface beside the point where it is `depth`. In low light, it
// may be behind the end of the map. There, 0 is what the map holds for nothing.
float SurfaceDepth(float depth, float2 offset, float2 depth_per_meter) {
  return max(depth + dot(offset, depth_per_meter), 0);
}

// How much of the light arrives, from 0 to 1.
float CascadeLight(ShadowCascade cascade, uint layer, float3 position,
                   float3 normal, float3 to_light, float turn) {
  const float texel = cascade.texel_size;
  // Away from the surface. A texel holds the depth at its center, so where
  // light comes from the side it is wrong by up to a texel times the slope.
  // This covers that for every slope.
  position += normal * (frame.shadow_bias * texel);
  const float3 clip =
      mul(cascade.clip_from_world, float4(position, 1)).xyz;
  const float2 center = float2(0.5 + 0.5 * clip.x, 0.5 - 0.5 * clip.y);

  float2 size;
  float layers;
  shadow_map.GetDimensions(size.x, size.y, layers);
  // From meters on the map, right and up, to texture coordinates.
  const float2 uv_per_meter = float2(1, -1) / (size * texel);
  // The surface goes on beside the point, and must not shadow itself there.
  const float3 right = normalize(cascade.clip_from_world[0].xyz);
  const float3 up = normalize(cascade.clip_from_world[1].xyz);
  const float2 depth_per_meter = -float2(dot(normal, right), dot(normal, up)) /
                                 (max(dot(normal, to_light), 0.05) *
                                  cascade.depth_range);

  const float max_radius = kMaxShadowBlur * texel;
  const float search_radius =
      min(frame.light_radius * kSoftDistance, max_radius);
  float distance_sum = 0;
  float blockers = 0;
  for (uint i = 0; i < kBlockerSamples; ++i) {
    // Much closer together in the middle: only there can things near the
    // surface hide the light.
    const float share = (i + 0.5) / kBlockerSamples;
    const float radius = search_radius * share * share;
    const float2 offset = SpiralDirection(i, turn) * radius;
    const int2 pixel = int2((center + offset * uv_per_meter) * size);
    const float stored = shadow_map.Load(int4(pixel, layer, 0));
    const float above =
        (stored - SurfaceDepth(clip.z, offset, depth_per_meter)) *
        cascade.depth_range;
    // Only what covers a part of the light, seen from this point.
    if (above > 0 && radius <= above * frame.light_radius + 1.5 * texel) {
      distance_sum += above;
      blockers += 1;
    }
  }
  if (blockers == 0) return 1;

  // At least wide enough to hide the texels.
  const float filter_radius =
      clamp(distance_sum / blockers * frame.light_radius, 1.5 * texel,
            max_radius);
  float shadow = 0;
  for (uint i = 0; i < kFilterSamples; ++i) {
    const float2 offset = SpiralDirection(i, turn) *
                          (filter_radius * sqrt((i + 0.5) / kFilterSamples));
    shadow += shadow_map.SampleCmpLevelZero(
        shadow_sampler, float3(center + offset * uv_per_meter, layer),
        SurfaceDepth(clip.z, offset, depth_per_meter));
  }
  return 1 - shadow / kFilterSamples;
}

// How much of the directional light arrives, from 0 to 1. `normal` is that of
// the surface without its normal map, and `pixel` the place in the picture.
float DirectionalShadow(float3 position, float3 normal, float2 pixel) {
  const float3 to_light =
      frame.directional_lights[frame.shadowed_light].to_light.xyz;
  if (dot(normal, to_light) <= 0) return 0;
  const float distance = -dot(
      position - mul(frame.world_from_view, float4(0, 0, 0, 1)).xyz,
      mul((float3x3)frame.world_from_view, float3(0, 0, 1)));
  uint i = 0;
  while (i < kShadowCascades && distance > frame.cascades[i].end) ++i;
  if (i == kShadowCascades) return 1;

  const float turn = InterleavedNoise(pixel);
  const ShadowCascade cascade = frame.cascades[i];
  const float light =
      CascadeLight(cascade, i, position, normal, to_light, turn);
  const float blend = saturate((distance - cascade.blend_start) /
                               (cascade.end - cascade.blend_start));
  if (blend <= 0) return light;
  // Beyond the last one, there are no shadows.
  const float next =
      i + 1 < kShadowCascades
          ? CascadeLight(frame.cascades[i + 1], i + 1, position, normal,
                         to_light, turn)
          : 1;
  return lerp(light, next, blend);
}
