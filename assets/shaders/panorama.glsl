// Equirectangular panoramas

// Where a direction is in one, and how that changes to the next pixels
struct PanoramaPlace {
  vec2 at, dx, dy;
};

// Longitude 0 (the image's center column) looks down -Z; the top row looks up
PanoramaPlace panoramaPlace(vec3 direction) {
  const vec2 at =
      vec2(atan(direction.x, -direction.z) / (2.0 * PI) + 0.5, asin(clamp(direction.y, -1.0, 1.0)) / PI + 0.5);
  // atan jumps from 1 to 0 at the back seam: without this the mip level there would be the smallest one, a line
  vec2 dx = dFdx(at), dy = dFdy(at);
  dx.x -= round(dx.x);
  dy.x -= round(dy.x);
  return PanoramaPlace(at, dx, dy);
}

// `turned`: the image's rotation around +Y, in whole turns
vec3 panoramaColor(Texture panorama, PanoramaPlace place, float turned) {
  const float edge = 0.5 / float(textureSize(sampler2DOf(panorama), 0).y); // it goes around, but not past the poles
  const vec2 at = vec2(place.at.x - turned, clamp(place.at.y, edge, 1.0 - edge));
  return textureGrad(sampler2DOf(panorama), at, place.dx, place.dy).rgb;
}
