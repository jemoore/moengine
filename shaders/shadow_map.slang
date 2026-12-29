// Draws objects as a light sees them, keeping only the depth.

#include "scene_data.slang"

float4 ShadowPosition(VertexInput input) {
  const float4 world = mul(FindInstance(input).world_from_object,
                           float4(input.position, 1));
  return mul(shadow_views[draw.shadow_view].clip_from_world, world);
}

[shader("vertex")]
float4 ShadowVs(VertexInput input) : SV_Position {
  return ShadowPosition(input);
}

struct MaskedOutput {
  float4 position : SV_Position;
  float4 uv : TEXCOORD0;
  float4 color : COLOR;
};

[shader("vertex")]
MaskedOutput ShadowMaskedVs(VertexInput input) {
  return {ShadowPosition(input), input.uv, input.color};
}

[shader("fragment")]
void ShadowMaskedPs(MaskedOutput input) {
  if (BaseColor(input.uv, input.color).a < material.alpha_cutoff) discard;
}
