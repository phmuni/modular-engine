#version 460
// The HDR scene, tone mapped and converted for display. Particles then draw on top in display space, where their
// colors were tuned, and composite.frag adds the bloom; with nothing to draw on top, this pass goes straight onto the
// screen and adds the bloom itself.

#include "textures.glsl"
#include "display.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture scene;
  Texture bloom; // none: without it
  float bloomStrength;
  float sharpening; // 0 (none) to 1
  int gammaCorrect;
} push;

vec3 displayedAt(ivec2 pixel) {
  const ivec2 last = textureSize(sampler2DOf(push.scene), 0) - 1;
  return displayed(push.gammaCorrect, texelFetch(sampler2DOf(push.scene), clamp(pixel, ivec2(0), last), 0).rgb);
}

// Away from the four pixels around it, as far as no color leaves the range they and it span with black and white (the
// limits of AMD's RCAS, see fsrRcas.frag): what is nearly flat or already sharp gains little
vec3 sharpened(vec3 color) {
  const ivec2 pixel = ivec2(uv * vec2(textureSize(sampler2DOf(push.scene), 0)));
  const vec3 a = displayedAt(pixel + ivec2(1, 0)), b = displayedAt(pixel - ivec2(1, 0));
  const vec3 c = displayedAt(pixel + ivec2(0, 1)), d = displayedAt(pixel - ivec2(0, 1));
  const vec3 low = min(min(a, b), min(c, d)), high = max(max(a, b), max(c, d));
  const vec3 toBlack = min(low, color) / max(4.0 * high, vec3(1e-4));
  const vec3 toWhite = (1.0 - max(high, color)) / max(4.0 - 4.0 * low, vec3(1e-4));
  const vec3 room = min(toBlack, toWhite);
  const float lobe = clamp(min(room.r, min(room.g, room.b)), 0.0, 0.1875) * push.sharpening;
  return clamp((color - lobe * (a + b + c + d)) / (1.0 - 4.0 * lobe), 0.0, 1.0);
}

void main() {
  vec3 color = displayed(push.gammaCorrect, textureLod(sampler2DOf(push.scene), uv, 0.0).rgb);
  if (push.sharpening > 0.0)
    color = sharpened(color);
  if (push.bloom.id != 0u)
    color = withBloom(push.gammaCorrect, color, textureLod(sampler2DOf(push.bloom), uv, 0.0).rgb * push.bloomStrength);
  outColor = vec4(color, 1.0);
}
