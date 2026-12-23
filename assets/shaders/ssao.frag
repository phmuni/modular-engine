#version 460
// Screen-space ambient occlusion from the depth prepass: a hemisphere of samples around each visible point, oriented
// by the normal rebuilt from the depth, counts how many of them are behind a nearer surface (see ssao.h).

#include "textures.glsl"
#include "depth.glsl"
#include "aoView.glsl"

layout(location = 0) out vec2 outOcclusion; // and how far the point is, for the blur and the lit shader

void main() {
  const ivec2 size = textureSize(sampler2DOf(push.depth), 0);
  const ivec2 pixel = min(ivec2(gl_FragCoord.xy) * push.depthScale, size - 1);
  const vec3 position = positionAt(pixel, size);
  outOcclusion = vec2(1.0, -position.z);
  if (texelFetch(sampler2DOf(push.depth), pixel, 0).r >= 1.0) // the sky
    return;

  const vec3 normal = normalAt(pixel, size, position);
  const vec3 random = vec3(texelFetch(sampler2DOf(push.noise), ivec2(gl_FragCoord.xy) & 3, 0).xy, 0.0);
  const vec3 tangent = normalize(random - normal * dot(random, normal));
  const mat3 basis = mat3(tangent, cross(normal, tangent), normal);

  const float bias = 0.025 + 0.002 * abs(position.z); // depth gets coarser with distance
  float occlusion = 0.0;
  for (int i = 0; i < push.sampleCount; ++i) {
    const vec3 at = position + basis * push.samples.at[i] * push.radius;
    if (at.z >= 0.0)
      continue;
    const vec2 uv = at.xy / (push.projInfo.xy * -at.z) * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
      continue;
    const float there = positionAt(ivec2(uv * vec2(size)), size).z;
    // A surface that is much nearer than the point is not what shades it
    if (there >= at.z + bias)
      occlusion += smoothstep(0.0, 1.0, push.radius / abs(position.z - there));
  }
  outOcclusion.x = pow(clamp(1.0 - occlusion / float(push.sampleCount), 0.0, 1.0), push.intensity);
}
