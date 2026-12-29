// How surfaces reflect light. See docs/design/02-renderer.md, section 4.
//
// `alpha` is the square of the roughness that artists set.

static const float kPi = 3.14159265358979;

// Less would make highlights so small that they flicker, and divide by zero.
static const float kMinRoughness = 0.045;

// GGX: how many of the microscopic facets are turned towards the half vector.
float DistributionGgx(float n_dot_h, float alpha) {
  const float a2 = alpha * alpha;
  const float d = (n_dot_h * a2 - n_dot_h) * n_dot_h + 1;
  return a2 / (kPi * d * d);
}

// Smith, height-correlated: how many facets are neither in shadow nor hidden,
// already divided by 4 * n_dot_v * n_dot_l.
float VisibilitySmith(float n_dot_v, float n_dot_l, float alpha) {
  const float a2 = alpha * alpha;
  const float v = n_dot_l * sqrt((n_dot_v - n_dot_v * a2) * n_dot_v + a2);
  const float l = n_dot_v * sqrt((n_dot_l - n_dot_l * a2) * n_dot_l + a2);
  return 0.5 / max(v + l, 1e-7);
}

// Schlick. `f0` is what is reflected when looking straight at the surface.
float3 Fresnel(float3 f0, float v_dot_h) {
  const float f = pow(saturate(1 - v_dot_h), 5);
  return f0 + (1 - f0) * f;
}

float3 SpecularBrdf(float3 f0, float alpha, float n_dot_v, float n_dot_l,
                    float n_dot_h, float v_dot_h) {
  return DistributionGgx(n_dot_h, alpha) *
         VisibilitySmith(n_dot_v, n_dot_l, alpha) * Fresnel(f0, v_dot_h);
}

// The table that brdf_table.slang makes holds, for an angle of view and a
// roughness, x and y such that uniform white light reflects as f0 * x + y.

// GGX ignores light that bounces between facets more than once. This factor for
// specular light adds it back, so that rough metals do not get darker.
float3 EnergyCompensation(float3 f0, float2 table) {
  return 1 + f0 * (1 / max(table.x + table.y, 1e-3) - 1);
}
