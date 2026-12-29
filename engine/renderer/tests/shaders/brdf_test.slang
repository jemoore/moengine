// Evaluates the functions of brdf.slang for brdf_test.cc.

#include "brdf.slang"

struct Input {
  float3 light;  // Directions in the space where +Z is the normal.
  float alpha;
  float3 view;
  float f0;
};

StructuredBuffer<Input> inputs : register(t0);
RWStructuredBuffer<float> outputs : register(u0);

[shader("compute")]
[numthreads(64, 1, 1)]
void SpecularCs(uint3 id : SV_DispatchThreadID) {
  uint count;
  uint stride;
  inputs.GetDimensions(count, stride);
  if (id.x >= count) return;
  const Input input = inputs[id.x];
  const float3 h = normalize(input.light + input.view);
  outputs[id.x] = SpecularBrdf(input.f0, input.alpha, input.view.z,
                               input.light.z, h.z, dot(input.view, h)).x;
}
