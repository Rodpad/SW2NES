// LCD pixel grid. Integrate the dark gaps across the output-pixel footprint so
// the pattern remains stable when a console pixel spans a fractional number of
// screen pixels. RGB stripes fade out where the screen cannot resolve them,
// and for curved pictures, where resampling them can produce rainbow moire.
float bandIntegral(float x, float lo, float hi) {
  return floor(x) * (hi - lo) + clamp(fract(x) - lo, 0.0, hi - lo);
}
float bandCoverage(float p, float footprint, float lo, float hi) {
  float d = max(footprint, 0.0001);
  return clamp((bandIntegral(p + d * 0.5, lo, hi) - bandIntegral(p - d * 0.5, lo, hi)) / d, 0.0, 1.0);
}
vec3 shade(vec2 f, vec2 pw) {
  vec2 p = f * nesSrc, footprint = max(fwidth(p), vec2(0.0001));
  vec3 c = srcAt(floor(min(p, nesSrc - 0.0001)) + 0.5);
  if (curve.x > 0.0) {
    vec2 base = floor(p - 0.5), sub = fract(p - 0.5);
    vec2 weight = clamp((sub - 0.5) / clamp(footprint, vec2(0.0001), vec2(1.0)) + 0.5, 0.0, 1.0);
    vec3 a = srcAt(base + vec2(0.5));
    vec3 b = srcAt(base + vec2(1.5, 0.5));
    vec3 c0 = srcAt(base + vec2(0.5, 1.5));
    vec3 d = srcAt(base + vec2(1.5));
    c = mix(mix(a, b, weight.x), mix(c0, d, weight.x), weight.y);
  }
  float gx = bandCoverage(p.x, footprint.x, 0.12, 0.88);
  float gy = bandCoverage(p.y, footprint.y, 0.12, 0.88);
  float grid = mix(0.32, 1.0, gx * gy);
  float resolved = smoothstep(3.0, 6.0, 1.0 / footprint.x) * (1.0 - step(0.0001, curve.x));
  vec3 stripes = vec3(bandCoverage(p.x, footprint.x, 0.0, 1.0/3.0),
                      bandCoverage(p.x, footprint.x, 1.0/3.0, 2.0/3.0),
                      bandCoverage(p.x, footprint.x, 2.0/3.0, 1.0));
  return c * grid * mix(vec3(1.0), 0.65 + 1.05 * stripes, resolved) * 1.15;
}
