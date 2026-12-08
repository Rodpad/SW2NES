// Scale2x (EPX / AdvMAME2x): doubles the resolution by rounding off
// diagonal staircase edges. Edges are found on the NES pixels themselves, so
// it also works with an NTSC signal (the colour then comes from the signal).
vec3 scaleShade(vec2 f, vec2 pw) {
  vec2 p = f * nesSrc; ivec2 i = ivec2(floor(p)); vec2 s = fract(p);
  vec3 P = fetchNes(i), A = fetchNes(i + ivec2(0, -1)), B = fetchNes(i + ivec2(1, 0)), C = fetchNes(i + ivec2(-1, 0)), D = fetchNes(i + ivec2(0, 1));
  bool left = s.x < 0.5, top = s.y < 0.5;
  vec2 c = vec2(i) + 0.5;
  if (top && left && C == A && C != D && A != B) return srcAt(c + vec2(0.0, -1.0));
  if (top && !left && A == B && A != C && B != D) return srcAt(c + vec2(1.0, 0.0));
  if (!top && left && D == C && D != B && C != A) return srcAt(c + vec2(-1.0, 0.0));
  if (!top && !left && B == D && B != A && D != C) return srcAt(c + vec2(0.0, 1.0));
  return srcAt(vec2(p.x, c.y));
}

// Filter the virtual ScaleX grid over the output pixel footprint, after its
// edge decisions. A narrow coverage ramp avoids nearest-neighbour stair-steps
// when a curved line crosses the output grid; flat rendering stays unchanged.
vec3 shade(vec2 f, vec2 pw) {
  if (curve.x <= 0.0) return scaleShade(f, pw);
  vec2 grid = nesSrc * 2.0;
  vec2 pixel = f * grid - 0.5;
  vec2 base = floor(pixel), sub = fract(pixel);
  vec2 width = clamp(fwidth(pixel), vec2(0.0001), vec2(1.0));
  vec2 weight = clamp((sub - 0.5) / width + 0.5, 0.0, 1.0);
  vec2 p = (base + 0.5) / grid, stepSize = 1.0 / grid;
  vec3 a = scaleShade(clamp(p, 0.0, 1.0), pw);
  vec3 b = weight.x > 0.0 ? scaleShade(clamp(p + vec2(stepSize.x, 0.0), 0.0, 1.0), pw) : a;
  if (weight.y <= 0.0) return mix(a, b, weight.x);
  vec3 c = scaleShade(clamp(p + vec2(0.0, stepSize.y), 0.0, 1.0), pw);
  vec3 d = weight.x > 0.0 ? scaleShade(clamp(p + stepSize, 0.0, 1.0), pw) : c;
  return mix(mix(a, b, weight.x), mix(c, d, weight.x), weight.y);
}
