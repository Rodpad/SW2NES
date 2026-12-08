// zfast-CRT style (after Greg Hogan's fast CRT shader): soft horizontal
// filtering, brightness-dependent scanlines, light aperture mask.
const float SCAN_DARK = 0.5, MASK_DARK = 0.25, BRIGHT = 1.2;
vec3 shade(vec2 f, vec2 pw) {
  vec2 p = f * src;
  float ly = f.y * consoleLines(), sy = fract(ly) - 0.5, k = scanlines(f);
  vec3 c = k > 0.0 ? linLine(p.x, floor(ly) + 0.5 + sy * 0.25) : lin(p);
  if (curve.x > 0.0 && k > 0.0) {
    // Curved: a console line's edge crosses the screen rows at a slant, and
    // a hard switch to the next line's colour there is a 1-pixel staircase.
    // Blend towards the two lines' average by how much of this pixel's
    // footprint lies past the edge (0 inside, 1 on it: continuous across).
    float width = clamp(fwidth(ly), 0.0001, 1.0);
    float past = clamp(1.0 - (0.5 - abs(sy)) * 2.0 / width, 0.0, 1.0);
    if (past > 0.0) {
      vec3 nb = linLine(p.x, floor(ly) + 0.5 + (sy < 0.0 ? -1.0 : 1.0));
      c = mix(c, 0.5 * (linLine(p.x, floor(ly) + 0.5) + nb), past);
    }
  }
  float l = luma(c);
  float sl = 1.0 - SCAN_DARK * (1.0 - l * 0.5) * smoothstep(0.0, 0.5, abs(sy) * (1.6 - l * 0.6));
  float m = mod(floor(pw.x), 3.0) == 2.0 ? 1.0 - MASK_DARK : 1.0;
  return c * mix(1.0, sl * BRIGHT, k) * m;
}
