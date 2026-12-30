// Lines of a constant width in pixels, for tools.

struct Line {
  float4 from;  // In world space.
  float4 to;
  float4 color;
};
struct LinePush {
  float4x4 clip_from_world;
  float2 size;  // Of the picture, in pixels.
  // How much farther than a surface a line may be and still count as being on
  // it: a share of the depth, and a fixed number.
  float2 tolerance;
};
[[vk::push_constant]] ConstantBuffer<LinePush> push;
StructuredBuffer<Line> lines : register(t0);
// Only one of them is bound.
Texture2D<float> depth_map : register(t1);
Texture2DMS<float> depth_map_multisampled : register(t2);

// From the middle of a line to where it is not visible any more, in pixels.
static const float kReach = 1.25;
// How much is seen of what is behind something.
static const float kHidden = 0.25;

struct LineVarying {
  float4 position : SV_Position;
  // How far it is from the middle, in pixels, times w, and w. The first divided
  // by the second changes evenly on the screen. `noperspective` is meant for
  // this, but Mesa's software driver makes it NaN where it cuts off a line that
  // is vertical on the screen.
  float2 side : TEXCOORD0;
  nointerpolation float4 color : COLOR;
};

[shader("vertex")]
LineVarying LineVs(uint vertex : SV_VertexID) {
  static const float2 kCorners[6] = {float2(0, -1), float2(1, -1), float2(0, 1),
                                     float2(0, 1),  float2(1, -1), float2(1, 1)};
  const float2 corner = kCorners[vertex % 6];
  const Line line = lines[vertex / 6];
  float4 a = mul(push.clip_from_world, float4(line.from.xyz, 1));
  float4 b = mul(push.clip_from_world, float4(line.to.xyz, 1));
  LineVarying result;
  const float side = corner.y * kReach;
  result.color = line.color;
  // Cut off at the near plane, behind which a place has no pixel. Depth is
  // reversed, so z = w there.
  const float near_a = a.w - a.z;
  const float near_b = b.w - b.z;
  if (near_a <= 0 && near_b <= 0) {
    result.side = float2(0, 1);
    result.position = float4(0, 0, -1, 1);  // Nothing.
    return result;
  }
  const float4 start = a;
  if (near_a < 0) a = lerp(a, b, near_a / (near_a - near_b));
  if (near_b < 0) b = lerp(b, start, near_b / (near_b - near_a));
  const float2 from = a.xy / a.w * push.size * 0.5;
  const float2 to = b.xy / b.w * push.size * 0.5;
  const float2 offset = to - from;
  const float length2 = dot(offset, offset);
  const float2 along = length2 > 1e-12 ? offset / sqrt(length2) : float2(1, 0);
  const float2 move = float2(-along.y, along.x) * side;
  result.position = corner.x > 0.5 ? b : a;
  result.position.xy += move / (push.size * 0.5) * result.position.w;
  result.side = float2(side, 1) * result.position.w;
  return result;
}

float4 ShadeLine(LineVarying input, float depth) {
  // Depth is reversed.
  const bool is_hidden =
      input.position.z * (1 + push.tolerance.x) + push.tolerance.y < depth;
  const float coverage = saturate(kReach - abs(input.side.x / input.side.y));
  return float4(input.color.rgb,
                input.color.a * coverage * (is_hidden ? kHidden : 1));
}

[shader("fragment")]
float4 LinePs(LineVarying input) : SV_Target {
  return ShadeLine(input, depth_map.Load(int3(int2(input.position.xy), 0)));
}

[shader("fragment")]
float4 LineMultisampledPs(LineVarying input) : SV_Target {
  return ShadeLine(input,
                   depth_map_multisampled.Load(int2(input.position.xy), 0));
}
