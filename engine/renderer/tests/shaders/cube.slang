// A lit, textured cube, for cube_scene.cc.

// ---- Texture: made by a compute shader, one mip level per dispatch ------

struct TexturePush {
  uint size;  // Of this mip level.
};
[[vk::push_constant]] ConstantBuffer<TexturePush> texture_push;
[[vk::image_format("rgba8")]] RWTexture2D<float4> texture_level : register(u0);

// Checkers with a frame and a red corner that shows orientation, averaged over
// the area of each texel.
[shader("compute")]
[numthreads(8, 8, 1)]
void TextureCs(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= texture_push.size)) return;
  float3 sum = 0;
  for (uint i = 0; i < 64; ++i) {
    const float2 offset = (float2(i % 8, i / 8) + 0.5) / 8;
    const float2 uv = (id.xy + offset) / texture_push.size;
    const uint2 cell = uint2(uv * 8);
    float3 color = (cell.x + cell.y) % 2 == 0 ? float3(0.8, 0.75, 0.6)
                                              : float3(0.1, 0.25, 0.4);
    if (all(cell == 0)) color = float3(0.8, 0.05, 0.05);
    if (any(abs(uv - 0.5) > 0.47)) color = 0.03;
    sum += color;
  }
  texture_level[id.xy] = float4(sum / 64, 1);
}

// ---- Drawing ------------------------------------------------------------

struct CubePush {
  float4x4 clip_from_world;
  float4x4 world_from_object;  // Rotation and translation only.
};
[[vk::push_constant]] ConstantBuffer<CubePush> cube_push;

Texture2D<float3> color_texture : register(t0);
SamplerState color_sampler : register(s0);

struct VertexInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float2 uv : TEXCOORD0;
};

struct VertexOutput {
  float4 position : SV_Position;
  float3 normal : NORMAL;
  float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput CubeVs(VertexInput input) {
  const float4 world =
      mul(cube_push.world_from_object, float4(input.position, 1));
  VertexOutput output;
  output.position = mul(cube_push.clip_from_world, world);
  output.normal = mul((float3x3)cube_push.world_from_object, input.normal);
  output.uv = input.uv;
  return output;
}

[shader("fragment")]
float4 CubePs(VertexOutput input) : SV_Target {
  const float3 light = normalize(float3(0.4, 1.0, 0.7));
  const float diffuse = saturate(dot(normalize(input.normal), light));
  const float3 color = color_texture.Sample(color_sampler, input.uv);
  return float4(color * (0.15 + 0.85 * diffuse), 1);
}
