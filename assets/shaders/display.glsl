// From the scene's light to what a display shows

// The highlight roll-off of Khronos PBR Neutral: colors below startCompression pass unchanged, so scenes keep their
// look, and brighter light compresses smoothly (keeping its hue) instead of clipping to flat white. Its toe, which
// darkens the shadows of brightly exposed scenes, is left out: this engine's scenes are mostly dim.
vec3 neutralTonemap(vec3 color) {
  const float startCompression = 0.8 - 0.04;
  const float desaturation = 0.15;
  const float peak = max(color.r, max(color.g, color.b));
  if (peak < startCompression)
    return color;
  const float d = 1.0 - startCompression;
  const float newPeak = 1.0 - d * d / (peak + d - startCompression);
  const float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
  return mix(color * (newPeak / peak), vec3(newPeak), g);
}

// With gamma-correct lighting the scene is linear: its highlights are compressed into range, then it is encoded.
// Without it, the scene already is display values, and only gets clamped.
vec3 displayed(int gammaCorrect, vec3 color) {
  if (gammaCorrect == 1)
    color = pow(neutralTonemap(max(color, vec3(0.0))), vec3(1.0 / 2.2));
  return clamp(color, 0.0, 1.0);
}

// The bloom is linear light: added in linear space, then encoded again
vec3 withBloom(int gammaCorrect, vec3 color, vec3 bloom) {
  return clamp(gammaCorrect == 1 ? pow(pow(color, vec3(2.2)) + bloom, vec3(1.0 / 2.2)) : color + bloom, 0.0, 1.0);
}
