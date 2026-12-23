// What ssao.frag and gtao.frag know of the geometry: the depth prepass, seen from the camera

layout(buffer_reference, scalar) readonly buffer Samples { vec3 at[]; };

layout(push_constant, scalar) uniform Push {
  vec4 projInfo; // viewPosition's
  Texture depth;
  int depthScale; // the pass may be smaller than the depth, by this factor
  float radius;
  float intensity;
  // SSAO
  Texture noise;   // 4x4 random rotations around the normal, repeated over the screen
  int sampleCount; // of the hemisphere's
  Samples samples; // in the +Z hemisphere, denser near the center
  // GTAO
  float maxReach; // how far it looks at most, in pixels of the depth: near the camera the radius is all of it
  int slices;     // directions looked along
  int steps;      // looks to each side of each
  int frame;      // turns the pattern each frame while the image is gathered over several (TAA)
} push;

vec3 positionAt(ivec2 pixel, ivec2 size) {
  pixel = clamp(pixel, ivec2(0), size - 1);
  return viewPosition(push.projInfo, (vec2(pixel) + 0.5) / vec2(size),
                      texelFetch(sampler2DOf(push.depth), pixel, 0).r);
}

// From the neighbors on the nearer side of each axis, so it holds at silhouette edges
vec3 normalAt(ivec2 pixel, ivec2 size, vec3 position) {
  const vec3 left = positionAt(pixel - ivec2(1, 0), size), right = positionAt(pixel + ivec2(1, 0), size);
  const vec3 down = positionAt(pixel - ivec2(0, 1), size), up = positionAt(pixel + ivec2(0, 1), size);
  // At the screen's edges only one neighbor exists
  const bool useRight = pixel.x == 0 || (pixel.x < size.x - 1 && abs(right.z - position.z) < abs(position.z - left.z));
  const bool useUp = pixel.y == 0 || (pixel.y < size.y - 1 && abs(up.z - position.z) < abs(position.z - down.z));
  return normalize(cross(useRight ? right - position : position - left, useUp ? up - position : position - down));
}
