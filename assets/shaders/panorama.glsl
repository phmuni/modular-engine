// Equirectangular panoramas

// Longitude 0 (the image's center column) looks down -Z; the top row looks up
vec3 panoramaColor(Texture panorama, vec3 direction) {
  const float edge = 0.5 / float(textureSize(sampler2DOf(panorama), 0).y); // it goes around, but not past the poles
  const vec2 at = vec2(atan(direction.x, -direction.z) / (2.0 * PI) + 0.5,
                       clamp(asin(clamp(direction.y, -1.0, 1.0)) / PI + 0.5, edge, 1.0 - edge));
  // atan jumps from 1 to 0 at the back seam: without this the mip level there would be the smallest one, a line
  vec2 dx = dFdx(at), dy = dFdy(at);
  dx.x -= round(dx.x);
  dy.x -= round(dy.x);
  return textureGrad(sampler2DOf(panorama), at, dx, dy).rgb;
}
