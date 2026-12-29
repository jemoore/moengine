// How much of the light from all around is blocked by what is close by: ground
// truth ambient occlusion. Jimenez et al. 2016, "Practical Real-Time Strategies
// for Accurate Indirect Occlusion".
//
// Three steps, each a dispatch: copy depth and normals at the size of the
// result, find the occlusion, and blur it.

#include "octahedral.slang"

static const float kPi = 3.14159265;
static const uint kDirections = 3;
static const uint kStepsPerSide = 6;

// As in occlusion_pass.cc.
struct OcclusionPush {
  // View depth is (x * depth + y) / (z * depth + w).
  float4 view_from_depth;
  float2 view_scale;     // Half the visible size at a distance of 1.
  float2 pixel_size;     // In clip space, of the full picture.
  uint2 size;            // Of the result.
  float2 sample_offset;  // From the middle of a pixel to where depth is known.
  uint scale;            // Pixels for each texel of the result, to each side.
  uint is_orthographic;
  float radius;  // In meters.
  float strength;
  // How many texels one meter covers, at a distance of 1.
  float texels_per_meter;
  float max_radius;  // In texels.
};
[[vk::push_constant]] ConstantBuffer<OcclusionPush> push;

// The place of a texel's surface in view space.
float3 ViewPosition(int2 texel, float depth) {
  const float2 pixel = texel * int(push.scale) + 0.5 + push.sample_offset;
  const float2 clip =
      float2(pixel.x * push.pixel_size.x - 1, 1 - pixel.y * push.pixel_size.y);
  const float4 m = push.view_from_depth;
  const float w = 1 / (m.z * depth + m.w);
  return float3(clip * push.view_scale * (push.is_orthographic != 0 ? 1 : w),
                (m.x * depth + m.y) * w);
}

bool IsInside(int2 texel) {
  return all(texel >= 0) && all(texel < int2(push.size));
}

// ---- Copy ----------------------------------------------------------------

Texture2D<float> full_depth : register(t3);
Texture2D<float2> full_normals : register(t4);
Texture2DMS<float> multisampled_depth : register(t5);
Texture2DMS<float2> multisampled_normals : register(t6);
[[vk::image_format("r32f")]] RWTexture2D<float> depth_copy : register(u1);
[[vk::image_format("rg16snorm")]] RWTexture2D<float2> normal_copy
    : register(u2);

[shader("compute")]
[numthreads(8, 8, 1)]
void OcclusionCopyCs(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= push.size)) return;
  const int2 pixel = int2(id.xy * push.scale);
  depth_copy[id.xy] = full_depth.Load(int3(pixel, 0));
  normal_copy[id.xy] = full_normals.Load(int3(pixel, 0));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void OcclusionCopyMultisampledCs(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= push.size)) return;
  const int2 pixel = int2(id.xy * push.scale);
  depth_copy[id.xy] = multisampled_depth.Load(pixel, 0);
  normal_copy[id.xy] = multisampled_normals.Load(pixel, 0);
}

// ---- Find ----------------------------------------------------------------

Texture2D<float> depth_map : register(t0);
Texture2D<float2> normal_map : register(t1);
[[vk::image_format("r8")]] RWTexture2D<float> result : register(u0);

// The light that arrives in a slice from straight ahead to the angle `horizon`.
// `normal` is the angle of the normal. Both are measured from the viewer.
float SliceLight(float horizon, float normal) {
  return 0.25 * (cos(normal) - cos(2 * horizon - normal) +
                 2 * horizon * sin(normal));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void OcclusionCs(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= push.size)) return;
  const int2 texel = int2(id.xy);
  const float depth = depth_map.Load(int3(texel, 0));
  if (depth <= 0) {  // The sky.
    result[id.xy] = 1;
    return;
  }
  const float3 position = ViewPosition(texel, depth);
  const float3 normal = OctahedralDecode(normal_map.Load(int3(texel, 0)));
  const float3 to_eye =
      push.is_orthographic != 0 ? float3(0, 0, 1) : -normalize(position);

  // If the radius covers too much of the picture, it shrinks. Samples far apart
  // would be slow and miss a lot.
  const float texels_per_meter =
      push.texels_per_meter / (push.is_orthographic != 0 ? 1 : -position.z);
  const float reach = min(push.radius * texels_per_meter, push.max_radius);
  const float radius = reach / texels_per_meter;

  // Each block of 4x4 texels has 16 directions and 4 distances. The blur covers
  // exactly one such block.
  const float turn =
      ((((texel.x + texel.y) & 3) << 2) + (texel.x & 3) + 0.5) / 16;
  const float shift = (((texel.y - texel.x) & 3) + 0.5) / 4;

  float light = 0;
  float open_light = 0;
  for (uint i = 0; i < kDirections; ++i) {
    // The slice contains the viewer and this direction.
    const float angle = (i + turn) * (kPi / kDirections);
    const float3 direction = float3(cos(angle), sin(angle), 0);
    const float3 across = direction - to_eye * dot(direction, to_eye);
    const float3 axis = normalize(cross(across, to_eye));
    const float3 in_slice = normal - axis * dot(normal, axis);
    const float share = length(in_slice);
    if (share < 1e-3) continue;
    const float tilt =
        (dot(in_slice, across) < 0 ? -1 : 1) *
        acos(clamp(dot(in_slice, to_eye) / share, -1, 1));

    // How high things rise above the surface to both sides, as the sine of the
    // angle. Measured from the surface, a plane gives 0 exactly.
    float2 rise = 0;
    for (uint side = 0; side < 2; ++side) {
      const float2 on_screen =
          float2(direction.x, -direction.y) * (side == 0 ? 1 : -1);
      for (uint j = 0; j < kStepsPerSide; ++j) {
        // Closer things matter more. At least 1, or it would be this texel.
        const float t = (j + shift) / kStepsPerSide;
        const int2 other =
            int2(round(texel + on_screen * max(t * t * reach, 1)));
        if (!IsInside(other)) continue;
        const float other_depth = depth_map.Load(int3(other, 0));
        if (other_depth <= 0) continue;
        const float3 offset = ViewPosition(other, other_depth) - position;
        const float distance2 = dot(offset, offset);
        // Fully up to half the radius, then less and less.
        const float weight = saturate(2 - 2 * sqrt(distance2) / radius);
        rise[side] = max(rise[side], weight * dot(offset, normal) /
                                         max(sqrt(distance2) * share, 1e-6));
      }
    }
    const float2 blocked = asin(saturate(rise));
    const float right = tilt + kPi / 2;
    const float left = tilt - kPi / 2;
    light += share * (SliceLight(max(right - blocked.x, 0), tilt) +
                      SliceLight(min(left + blocked.y, 0), tilt));
    open_light += share * (SliceLight(right, tilt) + SliceLight(left, tilt));
  }
  result[id.xy] = open_light > 0 ? saturate(light / open_light) : 1;
}

// ---- Blur ----------------------------------------------------------------

Texture2D<float> noisy : register(t2);

[shader("compute")]
[numthreads(8, 8, 1)]
void OcclusionBlurCs(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= push.size)) return;
  const int2 texel = int2(id.xy);
  const float depth = depth_map.Load(int3(texel, 0));
  if (depth <= 0) {
    result[id.xy] = 1;
    return;
  }
  const float3 position = ViewPosition(texel, depth);
  const float3 normal = OctahedralDecode(normal_map.Load(int3(texel, 0)));
  float sum = 0;
  float weights = 0;
  for (int y = -2; y <= 2; ++y) {
    for (int x = -2; x <= 2; ++x) {
      const int2 other = texel + int2(x, y);
      if (!IsInside(other)) continue;
      const float other_depth = depth_map.Load(int3(other, 0));
      if (other_depth <= 0) continue;
      // With half the weight at the border, this covers 4x4 texels.
      float weight = (abs(x) == 2 ? 0.5 : 1) * (abs(y) == 2 ? 0.5 : 1);
      // Only what continues the same surface.
      const float3 offset = ViewPosition(other, other_depth) - position;
      weight *= saturate(1 - abs(dot(offset, normal)) / (0.1 * push.radius));
      sum += weight * noisy.Load(int3(other, 0));
      weights += weight;
    }
  }
  // The texel itself always has a weight of 1.
  result[id.xy] = lerp(1, sum / weights, push.strength);
}
