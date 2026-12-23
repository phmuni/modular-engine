#version 460
// Blurs the AO at its own size: 16 taps around the pixel (the noise pattern's 4x4 period, so the pattern averages out),
// each weighted by how close its depth is to the pixel's, so occlusion does not bleed across edges. The lit shader
// brings it to the render size (screenOcclusion in surface.frag).

#include "textures.glsl"

layout(location = 0) out vec2 outOcclusion;

layout(push_constant, scalar) uniform Push {
  Texture image; // as ssao.frag and gtao.frag leave it, with its depth
} push;

const vec4 GATHERED_X = vec4(0.0, 1.0, 1.0, 0.0), GATHERED_Y = vec4(1.0, 1.0, 0.0, 0.0); // textureGather's order

void main() {
  const ivec2 pixel = ivec2(gl_FragCoord.xy);
  const float depth = texelFetch(sampler2DOf(push.image), pixel, 0).g;
  const float tolerance = 0.03 * depth + 0.03;
  const vec2 texel = 1.0 / vec2(textureSize(sampler2DOf(push.image), 0));

  float sum = 0.0, weights = 0.0;
  for (int n = 0; n < 4; ++n) { // four taps to a read; past the screen's edge the last pixels repeat
    const vec2 corner = vec2(ivec2(n & 1, n >> 1) * 2 - 1);
    const vec2 at = (vec2(pixel) + corner + 1.0) * texel;
    const vec4 occlusion = textureGather(sampler2DOf(push.image), at, 0);
    const vec4 apart = (textureGather(sampler2DOf(push.image), at, 1) - depth) / tolerance;
    const vec4 near = (1.0 - 0.2 * abs(corner.x + GATHERED_X)) * (1.0 - 0.2 * abs(corner.y + GATHERED_Y));
    const vec4 weight = near * exp(-apart * apart) + 1e-4;
    sum += dot(occlusion, weight);
    weights += dot(weight, vec4(1.0));
  }
  outOcclusion = vec2(sum / weights, depth);
}
