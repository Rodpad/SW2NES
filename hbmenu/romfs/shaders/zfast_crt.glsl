// zfast-CRT style (after Greg Hogan's fast CRT shader): soft horizontal
// filtering, brightness-dependent scanlines, light aperture mask.
const float SCAN_DARK = 0.5, MASK_DARK = 0.25, BRIGHT = 1.2;
vec3 shade(vec2 f, vec2 pw) {
  vec2 p = f * src;
  float ly = f.y * consoleLines(), sy = fract(ly) - 0.5, k = scanlines(f);
  vec3 c = k > 0.0 ? linLine(p.x, floor(ly) + 0.5 + sy * 0.25) : lin(p);
  if (curve.x > 0.0 && k > 0.0) {
    // Average coverage where a warped source row crosses the display pixel.
    float width = clamp(fwidth(ly), 0.0001, 1.0);
    float edge = smoothstep(0.5 - width * 0.5, 0.5, abs(sy));
    c = mix(c, lin(p), edge);
  }
  float l = luma(c);
  float sl = 1.0 - SCAN_DARK * (1.0 - l * 0.5) * smoothstep(0.0, 0.5, abs(sy) * (1.6 - l * 0.6));
  float m = mod(floor(pw.x), 3.0) == 2.0 ? 1.0 - MASK_DARK : 1.0;
  return c * mix(1.0, sl * BRIGHT, k) * m;
}
