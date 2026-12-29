// A triangle that covers the whole target, at the far end of the view.
float4 FullscreenPosition(uint vertex) {
  const float2 corner = float2((vertex << 1) & 2, vertex & 2);
  return float4(corner * 2 - 1, 0, 1);
}
