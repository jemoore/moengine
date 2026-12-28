// Shaders for graphics_probe_test.cc.

struct Push {
  float4x4 matrix;
  float4 a;
  float4 b;
};
[[vk::push_constant]] ConstantBuffer<Push> push;

// ---- Shared -------------------------------------------------------------

// Corners of two triangles. Not a strip: Metal cannot turn off primitive
// restart for those, and MoltenVK warns about it.
float2 RectangleCorner(uint id) {
  const float2 corners[6] = {float2(0, 0), float2(1, 0), float2(0, 1),
                             float2(0, 1), float2(1, 0), float2(1, 1)};
  return corners[id];
}

struct FullscreenOutput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

// One triangle that covers the target. +Y is up in clip space.
[shader("vertex")]
FullscreenOutput FullscreenVs(uint id : SV_VertexID) {
  FullscreenOutput output;
  output.uv = float2((id << 1) & 2, id & 2);
  output.position = float4(output.uv.x * 2 - 1, 1 - output.uv.y * 2, 0, 1);
  return output;
}

// A rectangle from push.a.xy to push.a.zw in clip space, at depth push.b.x.
[shader("vertex")]
float4 RectangleVs(uint id : SV_VertexID) : SV_Position {
  const float2 corner = RectangleCorner(id);
  return float4(lerp(push.a.xy, push.a.zw, corner), push.b.x, 1);
}

[shader("fragment")]
float4 ConstantPs() : SV_Target {
  return push.matrix[0];
}

// ---- Compute writes, graphics reads -------------------------------------

[[vk::image_format("rgba32f")]] RWTexture2D<float4> output_texture : register(u0);
RWStructuredBuffer<uint> output_buffer : register(u1);

[shader("compute")]
[numthreads(8, 8, 1)]
void PatternCs(uint3 id : SV_DispatchThreadID) {
  output_texture[id.xy] = float4(id.xy, id.x * id.y, 1);
  output_buffer[id.y * 64 + id.x] = id.x * 1000 + id.y;
}

Texture2D<float4> input_texture : register(t0);
StructuredBuffer<uint> input_buffer : register(t1);

[shader("fragment")]
float4 PatternPs(float4 position : SV_Position) : SV_Target {
  const uint2 pixel = uint2(position.xy);
  return float4(input_texture[pixel].xyz, input_buffer[pixel.y * 64 + pixel.x]);
}

// ---- Shadow cascades ----------------------------------------------------

Texture2DArray<float> shadow_maps : register(t2);
SamplerComparisonState shadow_sampler : register(s0);

// Whether each cascade shadows a point at depth push.b[cascade].
[shader("fragment")]
float4 CascadePs(FullscreenOutput input) : SV_Target {
  float4 result;
  for (uint i = 0; i < 4; ++i) {
    result[i] = shadow_maps.SampleCmpLevelZero(
        shadow_sampler, float3(input.uv, i), push.b[i]);
  }
  return result;
}

// ---- MSAA ---------------------------------------------------------------

Texture2DMS<float> depth_samples : register(t3);

[shader("fragment")]
float DepthSamplePs(float4 position : SV_Position) : SV_Target {
  return depth_samples.Load(int2(position.xy), 0);
}

// ---- Cubemap ------------------------------------------------------------

[[vk::image_format("rgba16f")]] RWTexture2DArray<float4> output_faces : register(u2);

// push.b.x is the mip level.
[shader("compute")]
[numthreads(1, 1, 1)]
void CubeWriteCs(uint3 id : SV_DispatchThreadID) {
  output_faces[id] = float4(id.z, push.b.x, 0.25, 1);
}

TextureCube<float4> cube : register(t4);
SamplerState linear_sampler : register(s1);
RWStructuredBuffer<float4> output_values : register(u3);

[shader("compute")]
[numthreads(6, 1, 1)]
void CubeReadCs(uint3 id : SV_DispatchThreadID) {
  const float3 directions[6] = {float3(1, 0, 0),  float3(-1, 0, 0),
                                float3(0, 1, 0),  float3(0, -1, 0),
                                float3(0, 0, 1),  float3(0, 0, -1)};
  // Half levels test blending between mips.
  output_values[id.y * 6 + id.x] =
      cube.SampleLevel(linear_sampler, directions[id.x], id.y * 0.5);
}

// ---- Instancing ---------------------------------------------------------

struct InstanceOutput {
  float4 position : SV_Position;
  nointerpolation float4 color : COLOR;
};

StructuredBuffer<float4> instance_colors : register(t5);

// Instances are vertical stripes, an eighth of the target wide.
[shader("vertex")]
InstanceOutput StripesVs(uint id : SV_VertexID, uint instance : SV_InstanceID) {
  const float2 corner = RectangleCorner(id);
  InstanceOutput output;
  output.position =
      float4((instance + corner.x) / 4 - 1, corner.y * 2 - 1, 0.5, 1);
  output.color = instance_colors[instance];
  return output;
}

[shader("fragment")]
float4 StripesPs(InstanceOutput input) : SV_Target {
  return input.color;
}

// ---- Load test ----------------------------------------------------------

struct MeshInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
};

struct MeshOutput {
  float4 position : SV_Position;
  float3 normal : NORMAL;
  float3 world : TEXCOORD0;
};

// push.a is the object's position and scale.
[shader("vertex")]
MeshOutput MeshVs(MeshInput input) {
  MeshOutput output;
  output.world = input.position * push.a.w + push.a.xyz;
  output.normal = input.normal;
  output.position = mul(push.matrix, float4(output.world, 1));
  return output;
}

// A cost similar to the planned renderer: one filtered shadow lookup, one
// microfacet light from the sun and 8 point lights.
[shader("fragment")]
float4 MeshPs(MeshOutput input) : SV_Target {
  const float3 n = normalize(input.normal);
  const float3 v = normalize(float3(0, 8, 30) - input.world);
  float3 color = 0.03;
  for (uint light = 0; light < 9; ++light) {
    const float angle = light * 0.7;
    float3 l = float3(cos(angle), 1.0, sin(angle)) * 20 - input.world;
    const float falloff = light == 0 ? 1 : 100 / dot(l, l);
    l = normalize(l);
    const float3 h = normalize(l + v);
    const float nl = saturate(dot(n, l));
    const float nv = saturate(dot(n, v)) + 1e-4;
    const float nh = saturate(dot(n, h));
    const float a2 = 0.1;
    const float d = a2 / (3.14159 * pow(nh * nh * (a2 - 1) + 1, 2));
    const float g = 0.5 / (nl * sqrt(nv * nv * (1 - a2) + a2) +
                           nv * sqrt(nl * nl * (1 - a2) + a2) + 1e-4);
    const float f = 0.04 + 0.96 * pow(1 - saturate(dot(v, h)), 5);
    color += (0.3 + d * g * f) * nl * falloff;
  }
  float shadow = 0;
  for (uint i = 0; i < 32; ++i) {
    const float2 offset =
        float2(cos(i * 2.4), sin(i * 2.4)) * sqrt(i / 32.0) * 0.004;
    const float2 uv = frac(input.world.xz * 0.02) + offset;
    shadow += shadow_maps.SampleCmpLevelZero(shadow_sampler,
                                             float3(uv, i & 3), 0.5);
  }
  return float4(color * (1 - shadow / 64), 1);
}

[shader("vertex")]
float4 MeshDepthVs(MeshInput input) : SV_Position {
  return mul(push.matrix, float4(input.position * push.a.w + push.a.xyz, 1));
}
