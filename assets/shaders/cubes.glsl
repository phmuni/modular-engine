// What the passes that draw into cube maps share (see ibl.h)

// The direction a texel of a cube face looks along (the cube map's own rules); faces: +X, -X, +Y, -Y, +Z, -Z
vec3 faceDirection(int face, vec2 uv) {
  const float s = uv.x * 2.0 - 1.0, t = uv.y * 2.0 - 1.0;
  const vec3 directions[6] = vec3[](vec3(1.0, -t, -s), vec3(-1.0, -t, s), vec3(s, 1.0, t), vec3(s, -1.0, -t),
                                    vec3(s, -t, 1.0), vec3(-s, -t, -1.0));
  return normalize(directions[face]);
}

// `count` points spread evenly over the unit square
vec2 hammersley(int i, int count) {
  return vec2(float(i) / float(count), float(bitfieldReverse(uint(i))) * 2.3283064365386963e-10);
}

// A half vector from the GGX distribution of a roughness whose square's square is a2, around +Z
vec3 ggxHalfVector(vec2 xi, float a2) {
  const float phi = 2.0 * PI * xi.x;
  const float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a2 - 1.0) * xi.y));
  return vec3(vec2(cos(phi), sin(phi)) * sqrt(1.0 - cosTheta * cosTheta), cosTheta);
}

// Axes with n as +Z
mat3 around(vec3 n) {
  const vec3 right = normalize(cross(abs(n.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), n));
  return mat3(right, cross(n, right), n);
}

// The mip level of a cube map whose texels cover as much as one of `count` samples taken with this density: with it a
// few samples do not show as noise, nor small bright lights as fireflies
float sampleLevel(float density, int count, float size) {
  const float texel = 4.0 * PI / (6.0 * size * size), covered = 1.0 / (float(count) * density + 1e-6);
  return max(0.5 * log2(covered / texel) + 1.0, 0.0);
}
