// Directions as two numbers from -1 to 1. Cigolle et al. 2014, "A Survey of
// Efficient Representations for Independent Unit Vectors".

#ifndef OCTAHEDRAL_SLANG
#define OCTAHEDRAL_SLANG

float2 OctahedralEncode(float3 n) {
  n /= abs(n.x) + abs(n.y) + abs(n.z);
  const float2 folded = (1 - abs(n.yx)) * select(n.xy >= 0, 1.0, -1.0);
  return n.z >= 0 ? n.xy : folded;
}

float3 OctahedralDecode(float2 e) {
  float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
  const float fold = saturate(-n.z);
  n.xy += select(n.xy >= 0, -fold, fold);
  return normalize(n);
}

#endif
