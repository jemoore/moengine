// Rectangles in front of the scene, for text and images of the game's UI.

struct Quad {
  float4 rect;  // Left, top, right, bottom.
  float4 uv;    // Of the same corners.
  float4 color;
  uint is_glyph;
  uint unused0;
  uint unused1;
  uint unused2;
};
struct OverlayPush {
  float2 size;  // Of the space of `rect`.
  uint first;
};
[[vk::push_constant]] ConstantBuffer<OverlayPush> push;
StructuredBuffer<Quad> quads : register(t0);
Texture2D<float> atlas : register(t1);
Texture2D<float4> image : register(t2);
SamplerState linear_clamp : register(s0);

struct OverlayVarying {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  nointerpolation uint quad : TEXCOORD1;
};

[shader("vertex")]
OverlayVarying OverlayVs(uint vertex : SV_VertexID) {
  static const float2 kCorners[6] = {float2(0, 0), float2(1, 0), float2(0, 1),
                                     float2(0, 1), float2(1, 0), float2(1, 1)};
  const float2 corner = kCorners[vertex % 6];
  const uint index = push.first + vertex / 6;
  const Quad quad = quads[index];
  const float2 place = lerp(quad.rect.xy, quad.rect.zw, corner) / push.size;
  OverlayVarying result;
  result.position = float4(place.x * 2 - 1, 1 - place.y * 2, 0, 1);
  result.uv = lerp(quad.uv.xy, quad.uv.zw, corner);
  result.quad = index;
  return result;
}

[shader("fragment")]
float4 OverlayPs(OverlayVarying input) : SV_Target {
  const Quad quad = quads[input.quad];
  if (quad.is_glyph != 0) {
    const float coverage = atlas.SampleLevel(linear_clamp, input.uv, 0);
    return float4(quad.color.rgb, quad.color.a * coverage);
  }
  return quad.color * image.Sample(linear_clamp, input.uv);
}
