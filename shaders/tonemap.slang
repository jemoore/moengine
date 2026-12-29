// The last pass: from linear light to what the display shows.

#include "fullscreen.slang"
#include "tonemap_curves.slang"

struct TonemapPush {
  uint tonemapper;
};
[[vk::push_constant]] ConstantBuffer<TonemapPush> push;
Texture2D<float4> scene_color : register(t0);

[shader("vertex")]
float4 TonemapVs(uint vertex : SV_VertexID) : SV_Position {
  return FullscreenPosition(vertex);
}

float3 SrgbFromLinear(float3 c) {
  return select(c <= 0.0031308, c * 12.92,
                1.055 * pow(max(c, 1e-6), 1 / 2.4) - 0.055);
}
float3 LinearFromSrgb(float3 c) {
  return select(c <= 0.04045, c / 12.92,
                pow((max(c, 0) + 0.055) / 1.055, 2.4));
}

[shader("fragment")]
float4 TonemapPs(float4 position : SV_Position) : SV_Target {
  const float3 color =
      Tonemap(scene_color.Load(int3(int2(position.xy), 0)).rgb,
              push.tonemapper);
  // Noise of less than one step of the output hides bands in smooth skies. The
  // target converts to sRGB, so the noise has to be added in that space.
  const float noise = frac(
      52.9829189 * frac(dot(floor(position.xy), float2(0.06711056, 0.00583715))));
  return float4(
      LinearFromSrgb(saturate(SrgbFromLinear(color) + (noise - 0.5) * 0.98 / 255)),
      1);
}
