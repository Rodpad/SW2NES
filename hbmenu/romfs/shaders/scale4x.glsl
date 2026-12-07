// Scale4x: two successive Scale2x passes, evaluated on demand without a framebuffer.
// https://www.scale2x.it/algorithm
ivec2 firstPass(ivec2 q) {
  q = clamp(q, ivec2(0), ivec2(nesSrc) * 2 - 1);
  ivec2 i = q / 2, sub = q - i * 2;
  vec3 b = fetchNes(i + ivec2(0,-1)), d = fetchNes(i + ivec2(-1,0));
  vec3 r = fetchNes(i + ivec2(1,0)), h = fetchNes(i + ivec2(0,1));
  if (b != h && d != r) {
    if (sub.x == 0 && sub.y == 0 && d == b) return i + ivec2(-1,0);
    if (sub.x == 1 && sub.y == 0 && b == r) return i + ivec2(1,0);
    if (sub.x == 0 && sub.y == 1 && d == h) return i + ivec2(-1,0);
    if (sub.x == 1 && sub.y == 1 && h == r) return i + ivec2(1,0);
  }
  return i;
}
vec3 shade(vec2 f, vec2 pw) {
  vec2 p = min(f * nesSrc * 2.0, nesSrc * 2.0 - vec2(0.0001));
  ivec2 q = ivec2(floor(p)), sub = ivec2(floor(fract(p) * 2.0));
  ivec2 cb = firstPass(q + ivec2(0,-1)), cd = firstPass(q + ivec2(-1,0));
  ivec2 cr = firstPass(q + ivec2(1,0)), ch = firstPass(q + ivec2(0,1));
  vec3 b = fetchNes(cb), d = fetchNes(cd), r = fetchNes(cr), h = fetchNes(ch);
  ivec2 result = firstPass(q);
  if (b != h && d != r) {
    if (sub.x == 0 && sub.y == 0 && d == b) result = cd;
    else if (sub.x == 1 && sub.y == 0 && b == r) result = cr;
    else if (sub.x == 0 && sub.y == 1 && d == h) result = cd;
    else if (sub.x == 1 && sub.y == 1 && h == r) result = cr;
  }
  return srcAt(vec2(result) + 0.5);
}
