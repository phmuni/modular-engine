#version 460
// Ground-truth ambient occlusion (GTAO): the other way Ssao computes the AO, from the same depth prepass. Around each
// visible point it looks along a few directions on the screen for how high the geometry rises on either side (the
// horizons), and integrates how much of the sky is left between them, weighted by the surface's normal. It is closer to
// the real thing than counting samples: no dark halos, and creases darken evenly.

#include "textures.glsl"
#include "numbers.glsl"
#include "depth.glsl"
#include "aoView.glsl"

layout(location = 0) out vec2 outOcclusion; // as ssao.frag's

// How high (the cosine from the view direction) the geometry at `pixel` rises above the point, if above `horizon`
float risen(float horizon, float low, ivec2 pixel, ivec2 depthSize, vec3 position, vec3 viewDir) {
  if (pixel.x < 0 || pixel.y < 0 || pixel.x >= depthSize.x || pixel.y >= depthSize.y)
    return horizon;
  vec3 delta = positionAt(pixel, depthSize) - position;
  float distance = length(delta);
  if (distance < 1e-5)
    return horizon;
  // What is farther than the radius stops counting, over its last part
  float counts = clamp((push.radius - distance) / (push.radius * 0.6), 0.0, 1.0);
  return max(horizon, mix(low, dot(delta, viewDir) / distance, counts));
}

float arc(float horizon, float n, float cosN, float sinN) {
  return 0.25 * (cosN + 2.0 * horizon * sinN - cos(2.0 * horizon - n));
}

void main() {
  const ivec2 depthSize = textureSize(sampler2DOf(push.depth), 0);
  const ivec2 pixel = min(ivec2(gl_FragCoord.xy) * push.depthScale, depthSize - 1);
  vec3 position = positionAt(pixel, depthSize);
  outOcclusion = vec2(1.0, -position.z);
  if (texelFetch(sampler2DOf(push.depth), pixel, 0).r >= 1.0) // the sky
    return;

  const vec3 normal = normalAt(pixel, depthSize, position);
  vec3 viewDir = normalize(-position);

  // The radius on the screen; too small to look around in, there is nothing to find
  float reach = push.radius / (push.projInfo.y * -position.z) * 0.5 * float(depthSize.y);
  if (reach < 1.5)
    return;
  reach = min(reach, push.maxReach);
  // Off the surface a little, as the depth is coarse
  position += normal * (0.002 * -position.z);

  // A 4x4 pattern the blur averages out: which way the directions are turned, and how far along the first look is
  ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
  float turn = (float(((cell.x + cell.y) & 3) * 4 + (cell.x & 3)) + 0.5) / 16.0;
  float along = (float((cell.y - cell.x) & 3) + 0.5) / 4.0;
  turn = fract(turn + float(push.frame) * 0.61803399);
  along = fract(along + float(push.frame) * 0.75487767);

  float visible = 0.0;
  for (int s = 0; s < push.slices; ++s) {
    float angle = (float(s) + turn) * PI / float(push.slices);
    vec2 direction = vec2(cos(angle), sin(angle));

    // The plane the direction and the view make, and the normal in it
    vec3 side = vec3(direction, 0.0);
    vec3 across = side - dot(side, viewDir) * viewDir;
    vec3 axis = normalize(cross(side, viewDir));
    vec3 flatNormal = normal - axis * dot(normal, axis);
    float flatLength = length(flatNormal);
    if (flatLength < 1e-4) {
      visible += 1.0;
      continue;
    }
    float cosN = clamp(dot(flatNormal, viewDir) / flatLength, -1.0, 1.0);
    float n = sign(dot(across, flatNormal)) * acos(cosN);
    float sinN = sin(n);

    // The lowest the horizons can be is the surface itself
    float low0 = cos(n + PI * 0.5), low1 = cos(n - PI * 0.5);
    float horizon0 = low0, horizon1 = low1;
    for (int i = 0; i < push.steps; ++i) {
      float t = (float(i) + along) / float(push.steps);
      vec2 offset = direction * max(t * t * reach, float(push.depthScale) + float(i));
      horizon0 = risen(horizon0, low0, pixel + ivec2(round(offset)), depthSize, position, viewDir);
      horizon1 = risen(horizon1, low1, pixel - ivec2(round(offset)), depthSize, position, viewDir);
    }
    float h0 = -acos(clamp(horizon1, -1.0, 1.0)), h1 = acos(clamp(horizon0, -1.0, 1.0));
    visible += flatLength * (arc(h0, n, cosN, sinN) + arc(h1, n, cosN, sinN));
  }
  outOcclusion.x = pow(clamp(visible / float(push.slices), 0.0, 1.0), push.intensity);
}
