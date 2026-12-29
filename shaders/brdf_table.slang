// Fills the table that brdf.slang describes: n_dot_v to the right, roughness
// down.

#include "brdf.slang"

[[vk::image_format("rg16f")]] RWTexture2D<float2> table : register(u0);

static const uint kSamples = 1024;

// Evenly spread points in the unit square.
float2 Hammersley(uint i) {
  return float2((i + 0.5) / kSamples, reversebits(i) * 2.3283064365386963e-10);
}

// A half vector, chosen among the facets that `v` can see. Choosing among all
// facets needs a thousand times the samples to be as exact at flat angles.
// Dupuy and Benyoub 2023, "Sampling Visible GGX Normals with Spherical Caps".
float3 SampleVisibleFacet(float3 v, float alpha, float2 random) {
  const float3 stretched = normalize(float3(alpha * v.xy, v.z));
  const float z = (1 - random.x) * (1 + stretched.z) - stretched.z;
  const float sine = sqrt(saturate(1 - z * z));
  const float phi = 2 * kPi * random.y;
  const float3 h = float3(sine * cos(phi), sine * sin(phi), z) + stretched;
  return normalize(float3(alpha * h.xy, h.z));
}

// The part of Smith's shadowing for one direction.
float Lambda(float cosine, float alpha) {
  return 0.5 * sqrt(1 + alpha * alpha * (1 / (cosine * cosine) - 1)) - 0.5;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void BrdfTableCs(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  table.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  const float2 position = (id.xy + 0.5) / size;
  const float n_dot_v = position.x;
  const float roughness = max(position.y, kMinRoughness);
  const float alpha = roughness * roughness;
  const float3 v = float3(sqrt(1 - n_dot_v * n_dot_v), 0, n_dot_v);
  const float lambda_v = Lambda(n_dot_v, alpha);

  float2 sum = 0;
  for (uint i = 0; i < kSamples; ++i) {
    const float3 h = SampleVisibleFacet(v, alpha, Hammersley(i));
    const float v_dot_h = dot(v, h);
    const float n_dot_l = 2 * v_dot_h * h.z - n_dot_v;
    if (n_dot_l <= 0 || v_dot_h <= 0) continue;
    // What is left of the specular formula, divided by the density.
    const float weight =
        (1 + lambda_v) / (1 + lambda_v + Lambda(n_dot_l, alpha));
    const float f = pow(saturate(1 - v_dot_h), 5);
    sum += float2(1 - f, f) * weight;
  }
  table[id.xy] = sum / kSamples;
}
