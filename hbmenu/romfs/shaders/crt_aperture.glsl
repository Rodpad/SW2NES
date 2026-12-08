// CRT-Aperture style (after EasyMode's crt-aperture): sharp pixels, soft
// scanlines, a strong aperture-grille mask and halation glow.
const float SCAN_LOW = 0.5, SCAN_HIGH = 0.85, MASK = 0.55, GLOW = 0.15, BRIGHT = 1.45;
vec3 shade(vec2 f, vec2 pw) {
  // y in console lines (sharp pixels and scanlines per line); x and the glow in picture texels
  vec2 grid = vec2(src.x, consoleLines()), scale = size / grid, texel = f * src, gp = f * grid, base = floor(gp), s = fract(gp);
  vec2 range = max(vec2(0.0), 0.5 - 0.5 / scale), d = s - 0.5;
  vec2 at = base + (d - clamp(d, -range, range)) * scale + 0.5;
  float k = scanlines(f);
  vec3 c = k > 0.0 ? linLine(at.x, at.y) : lin(vec2(at.x, texel.y));
  c *= c;
  float l = luma(c), dy = abs(s.y - 0.5) * 2.0;
  float scanW = mix(SCAN_LOW, SCAN_HIGH, sqrt(l));
  // lines too fine to draw: their average brightness (about 0.36 dark, 0.59 bright)
  c *= mix(mix(0.36, 0.59, sqrt(l)), exp(-pow(dy / scanW, 2.0) * 1.5), k);
  vec3 g = lin(texel + vec2(-1.5, -0.5)) + lin(texel + vec2(1.5, 0.5)) + lin(texel + vec2(0.5, -1.5)) + lin(texel + vec2(-0.5, 1.5));
  g *= 0.25; g *= g;
  float x = mod(floor(pw.x), 3.0);
  vec3 m = vec3(1.0 - MASK); if (x == 0.0) m.r = 1.0; else if (x == 1.0) m.g = 1.0; else m.b = 1.0;
  c = c * m * BRIGHT + g * GLOW;
  return sqrt(max(c, 0.0));
}
