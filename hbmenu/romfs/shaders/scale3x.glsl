// Scale3x by Andrea Mazzoleni: https://www.scale2x.it/algorithm
// Edge comparisons use the unfiltered game pixels; colours use the selected signal.
vec3 scaleShade(vec2 f, vec2 pw) {
  vec2 p = min(f * nesSrc, nesSrc - vec2(0.0001));
  ivec2 i = ivec2(floor(p)), sub = ivec2(floor(fract(p) * 3.0));
  vec3 a = fetchNes(i + ivec2(-1,-1)), b = fetchNes(i + ivec2(0,-1)), c = fetchNes(i + ivec2(1,-1));
  vec3 d = fetchNes(i + ivec2(-1,0)), e = fetchNes(i), g = fetchNes(i + ivec2(-1,1));
  vec3 h = fetchNes(i + ivec2(0,1)), j = fetchNes(i + ivec2(1,1)), r = fetchNes(i + ivec2(1,0));
  ivec2 pick = ivec2(0);
  if (b != h && d != r) {
    bool db = d == b, br = b == r, dh = d == h, hr = h == r;
    if (sub.y == 0 && sub.x == 0 && db) pick = ivec2(-1,0);
    else if (sub.y == 0 && sub.x == 1 && ((db && e != c) || (br && e != a))) pick = ivec2(0,-1);
    else if (sub.y == 0 && sub.x == 2 && br) pick = ivec2(1,0);
    else if (sub.y == 1 && sub.x == 0 && ((db && e != g) || (dh && e != a))) pick = ivec2(-1,0);
    else if (sub.y == 1 && sub.x == 2 && ((br && e != j) || (hr && e != c))) pick = ivec2(1,0);
    else if (sub.y == 2 && sub.x == 0 && dh) pick = ivec2(-1,0);
    else if (sub.y == 2 && sub.x == 1 && ((dh && e != j) || (hr && e != g))) pick = ivec2(0,1);
    else if (sub.y == 2 && sub.x == 2 && hr) pick = ivec2(1,0);
  }
  return srcAt(vec2(i + pick) + 0.5);
}

// Filter the virtual ScaleX grid over the output pixel footprint, after its
// edge decisions. A narrow coverage ramp avoids nearest-neighbour stair-steps
// when a curved line crosses the output grid; flat rendering stays unchanged.
vec3 shade(vec2 f, vec2 pw) {
  if (curve.x <= 0.0) return scaleShade(f, pw);
  vec2 grid = nesSrc * 3.0;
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
