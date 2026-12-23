#version 460
// Bloom, first half: each pass halves the image with a 13-tap filter (Jimenez, "Next Generation Post Processing in
// Call of Duty: Advanced Warfare"), which keeps small bright spots from flickering as they move.

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture source;
  vec2 texel; // one texel of the source
  int prefilter; // the first pass keeps only what is brighter than the threshold
  float threshold;
  float knee; // softens the threshold, so highlights fade in rather than switch on
} push;

vec3 tap(vec2 offset) { return texture(sampler2DOf(push.source), uv + offset * push.texel).rgb; }

vec3 thresholded(vec3 color) {
  float brightness = max(color.r, max(color.g, color.b));
  float soft = clamp(brightness - push.threshold + push.knee, 0.0, 2.0 * push.knee);
  soft = soft * soft / (4.0 * push.knee + 1e-5);
  float contribution = max(soft, brightness - push.threshold) / max(brightness, 1e-5);
  return color * contribution;
}

void main() {
  vec3 a = tap(vec2(-2.0, 2.0)), b = tap(vec2(0.0, 2.0)), c = tap(vec2(2.0, 2.0));
  vec3 d = tap(vec2(-2.0, 0.0)), e = tap(vec2(0.0, 0.0)), f = tap(vec2(2.0, 0.0));
  vec3 g = tap(vec2(-2.0, -2.0)), h = tap(vec2(0.0, -2.0)), i = tap(vec2(2.0, -2.0));
  vec3 j = tap(vec2(-1.0, 1.0)), k = tap(vec2(1.0, 1.0));
  vec3 l = tap(vec2(-1.0, -1.0)), m = tap(vec2(1.0, -1.0));

  vec3 color = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
  if (push.prefilter == 1)
    color = thresholded(color);
  outColor = vec4(max(color, vec3(0.0)), 1.0);
}
