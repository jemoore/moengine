// Patterns for taking samples. They depend on the place in the picture only, so
// equal frames give equal pictures.

#ifndef NOISE_SLANG
#define NOISE_SLANG

// Fixed noise from 0 to 1 that differs between neighbors. Jimenez 2014, "Next
// Generation Post Processing in Call of Duty: Advanced Warfare".
float InterleavedNoise(float2 pixel) {
  return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// Points that fill a disk evenly if their radius is sqrt((i + 0.5) / count).
float2 SpiralDirection(uint i, float turn) {
  const float angle = 2.39996323 * i + 6.2831853 * turn;
  return float2(cos(angle), sin(angle));
}

// Where two walls meet, samples beside a point on one of them see the other one.
// That must not count as something in the way. So a sample counts only what is
// at least this many times as far above the surface as the sample is from the
// point. This is enough if light meets both walls at 15 degrees or more.
static const float kRiseToCount = 4;

#endif
