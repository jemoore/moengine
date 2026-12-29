// Maps light of any brightness to the range from 0 to 1. Linear on both sides.

// Khronos PBR Neutral. Colors up to about 0.8 stay almost as they are.
// https://github.com/KhronosGroup/ToneMapping
float3 TonemapNeutral(float3 color) {
  const float start = 0.8 - 0.04;
  const float desaturation = 0.15;
  const float low = min(color.r, min(color.g, color.b));
  const float offset = low < 0.08 ? low - 6.25 * low * low : 0.04;
  color -= offset;
  const float peak = max(color.r, max(color.g, color.b));
  if (peak < start) return color;
  const float d = 1 - start;
  const float new_peak = 1 - d * d / (peak + d - start);
  color *= new_peak / peak;
  const float g = 1 - 1 / (desaturation * (peak - new_peak) + 1);
  return lerp(color, new_peak.xxx, g);
}

// The fit of the ACES reference by Stephen Hill.
float3 TonemapAces(float3 color) {
  const float3 a = float3(dot(float3(0.59719, 0.35458, 0.04823), color),
                          dot(float3(0.07600, 0.90834, 0.01566), color),
                          dot(float3(0.02840, 0.13383, 0.83777), color));
  const float3 b = (a * (a + 0.0245786) - 0.000090537) /
                   (a * (0.983729 * a + 0.4329510) + 0.238081);
  return saturate(float3(dot(float3(1.60475, -0.53108, -0.07367), b),
                         dot(float3(-0.10208, 1.10813, -0.00605), b),
                         dot(float3(-0.00327, -0.07276, 1.07602), b)));
}

// The numbers are those of the C++ enum Tonemapper.
float3 Tonemap(float3 color, uint tonemapper) {
  // A larger number would become infinite below.
  color = clamp(color, 0, 65504);
  if (tonemapper == 0) return TonemapNeutral(color);
  if (tonemapper == 1) return TonemapAces(color);
  return saturate(color);
}
