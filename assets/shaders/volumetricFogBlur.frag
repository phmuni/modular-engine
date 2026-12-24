#version 460
// The volumetric fog's picture (volumetricFog.frag) blurred at its own half size, to average out the 4x4 pattern its
// steps start with, then brought to the scene's size. Both keep to what is as far away, so that the fog of what is
// behind does not spill over edges.

#include "textures.glsl"
#include "depth.glsl"

layout(location = 0) out vec4 outColor; // what the fog adds; alpha: how much of the scene it hides

layout(push_constant, scalar) uniform Push {
  Texture fog;
  Texture fogDepth;   // how far each pixel of it is
  Texture sceneDepth; // to bring it to the scene's size; none: to blur it
  vec2 depthInfo;     // viewDepth's
} push;

void main() {
  const bool toScene = push.sceneDepth.id != 0u;
  ivec2 size = textureSize(sampler2DOf(push.fog), 0);
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  float z;
  ivec2 first;
  int across;
  vec2 part = vec2(0.0);
  if (toScene) {
    z = viewDepth(push.depthInfo, texelFetch(sampler2DOf(push.sceneDepth), pixel, 0).r);
    vec2 at = gl_FragCoord.xy * 0.5 - 0.5; // the four around
    first = ivec2(floor(at));
    part = at - vec2(first);
    across = 2;
  } else {
    z = texelFetch(sampler2DOf(push.fogDepth), pixel, 0).r;
    first = pixel - 1;
    across = 4;
  }
  float tolerance = 0.05 * abs(z) + 0.05;

  vec4 sum = vec4(0.0);
  float weights = 0.0;
#define TAP(x, y, share)                                                                                               \
  {                                                                                                                    \
    const ivec2 tap = clamp(first + ivec2(x, y), ivec2(0), size - 1);                                                  \
    const float apart = (texelFetch(sampler2DOf(push.fogDepth), tap, 0).r - z) / tolerance;                            \
    const float weight = (share) * (exp(-apart * apart) + 1e-4);                                                       \
    sum += texelFetch(sampler2DOf(push.fog), tap, 0) * weight;                                                         \
    weights += weight;                                                                                                 \
  }
#define ROW(y) TAP(0, y, 1.0) TAP(1, y, 1.0) TAP(2, y, 1.0) TAP(3, y, 1.0)
  if (toScene) {
    TAP(0, 0, (1.0 - part.x) * (1.0 - part.y) + 1e-3)
    TAP(1, 0, part.x * (1.0 - part.y) + 1e-3)
    TAP(0, 1, (1.0 - part.x) * part.y + 1e-3)
    TAP(1, 1, part.x * part.y + 1e-3)
  } else {
    ROW(0) ROW(1) ROW(2) ROW(3)
  }
#undef ROW
#undef TAP
  outColor = sum / weights;
}
