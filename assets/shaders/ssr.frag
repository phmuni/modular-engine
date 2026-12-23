#version 460
// Screen-space reflections (see ssr.h): each glossy pixel's reflection ray is marched through the prepass depth, and
// what it meets is looked up in the last frame's scene color, as this frame's is not there yet.

#include "textures.glsl"
#include "depth.glsl"
#include "octahedral.glsl"
#include "screenRay.glsl"

layout(location = 0) out vec4 outColor;          // the light reflected, and how sure it is
layout(location = 1) out vec2 outDepthRoughness; // how far the pixel is and its roughness, for ssrUpsample.frag

struct SsrData {
  mat4 projection;
  mat4 viewToPreviousClip; // from this frame's camera space to the last frame's picture, without its TAA shift
  Texture depth;
  Texture surface;  // the prepass': octahedral view normal, roughness
  Texture previous; // the last frame's scene color, linear; none: there was no last frame
  int depthScale;   // 2 for half resolution, 1 for full
  int steps;
  float reach;
  float thickness;
  float roughest; // what is rougher reflects nothing
  float intensity;
  float near;
  int frame; // turns the noise each frame while the image is gathered over several (TAA)
};
layout(buffer_reference, scalar) readonly buffer Settings { SsrData data; };
layout(push_constant, scalar) uniform Push { Settings settings; } push;
#define ssr push.settings.data

// Interleaved gradient noise (Jimenez 2014)
float noiseAt(vec2 pixel, int frame) {
  pixel += float(frame & 63) * vec2(5.588238);
  return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

void main() {
  const ivec2 size = textureSize(sampler2DOf(ssr.depth), 0);
  const ivec2 pixel = clamp(ivec2(gl_FragCoord.xy) * ssr.depthScale, ivec2(0), size - 1);
  const float depth = texelFetch(sampler2DOf(ssr.depth), pixel, 0).r;
  const vec3 surface = texelFetch(sampler2DOf(ssr.surface), pixel, 0).rgb;
  const vec2 info = vec2(ssr.projection[2][2], ssr.projection[3][2]);
  outColor = vec4(0.0);
  outDepthRoughness = vec2(viewDepth(info, depth), surface.b);
  if (ssr.previous.id == 0u || depth >= 1.0 || surface.b >= ssr.roughest || ssr.intensity <= 0.0)
    return;

  // The projection's shift (TAA's, a part of a pixel) taken back
  const vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0 + vec2(ssr.projection[2][0], ssr.projection[2][1]);
  const vec3 origin = vec3(ndc / vec2(ssr.projection[0][0], ssr.projection[1][1]), -1.0) * outDepthRoughness.x;
  const ScreenRay ray = ScreenRay(ssr.depth, ssr.projection, ssr.near, ssr.reach, ssr.thickness, ssr.steps,
                                  noiseAt(gl_FragCoord.xy, ssr.frame));
  const ScreenHit hit = marchScreen(ray, origin, decodeOctahedral(surface.rg));
  if (!hit.found)
    return;
  const vec4 clip = ssr.viewToPreviousClip * vec4(hit.at, 1.0);
  if (clip.w <= 1e-5)
    return;
  const vec2 place = clip.xy / clip.w * 0.5 + 0.5;
  if (any(lessThan(place, vec2(0.0))) || any(greaterThan(place, vec2(1.0))))
    return;
  const vec3 color = textureLod(sampler2DOf(ssr.previous), place, 0.0).rgb;
  if (any(isnan(color)) || any(isinf(color)))
    return;
  const float sure = reflectionSureness(hit, place, ssr.reach, surface.b, ssr.roughest) * ssr.intensity;
  outColor = vec4(clamp(color, vec3(0.0), vec3(64.0)), clamp(sure, 0.0, 1.0));
}
