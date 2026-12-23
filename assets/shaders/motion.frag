#version 460
// How far across the picture this point moved since the last frame, as a share of it (see motion.vert)

#include "textures.glsl"
#include "depth.glsl"
#include "frame.glsl"
#include "draw.glsl"

layout(location = 0) in vec4 vNow;
layout(location = 1) in vec4 vBefore;
layout(location = 0) out vec2 outMotion;

void main() {
  // Only what is seen: what is behind something, or cut out of the model, is not what is in the picture
  const vec2 info = vec2(frame.projection[2][2], frame.projection[3][2]);
  const float mine = viewDepth(info, gl_FragCoord.z);
  const float seen = viewDepth(info, texelFetch(sampler2DOf(frame.opaqueDepth), ivec2(gl_FragCoord.xy), 0).r);
  if (abs(mine - seen) > 2.0 * fwidth(mine) + 0.002 * mine + 0.001 || vBefore.w < 0.01) // nor what was behind it
    discard;
  outMotion = (vNow.xy / vNow.w - vBefore.xy / vBefore.w) * 0.5;
}
