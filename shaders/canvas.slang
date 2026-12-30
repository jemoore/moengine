// The triangles of a Canvas.

struct CanvasPush {
  float2 size;  // Of the space of the positions.
};
[[vk::push_constant]] ConstantBuffer<CanvasPush> push;
ByteAddressBuffer vertices : register(t0);
Texture2D<float4> image : register(t1);
SamplerState linear_clamp : register(s0);

struct CanvasVarying {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float4 color : TEXCOORD1;
};

float3 LinearFromSrgb(float3 color) {
  return select(color <= 0.04045, color / 12.92,
                pow((color + 0.055) / 1.055, 2.4));
}

[shader("vertex")]
CanvasVarying CanvasVs(uint index : SV_VertexID) {
  // As CanvasVertex, which has 20 bytes.
  const float4 place = asfloat(vertices.Load4(index * 20));
  const uint color = vertices.Load(index * 20 + 16);
  const float4 srgb =
      float4(color & 255, (color >> 8) & 255, (color >> 16) & 255, color >> 24) /
      255;
  const float2 position = place.xy / push.size;
  CanvasVarying result;
  result.position = float4(position.x * 2 - 1, 1 - position.y * 2, 0, 1);
  result.uv = place.zw;
  result.color = float4(LinearFromSrgb(srgb.rgb), srgb.a);
  return result;
}

[shader("fragment")]
float4 CanvasPs(CanvasVarying input) : SV_Target {
  return input.color * image.Sample(linear_clamp, input.uv);
}
