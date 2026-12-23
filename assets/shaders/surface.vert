#version 460
// The vertices of models: in the lit passes and the depth prepass, and with DEPTH_ONLY where only depth is written.
// The camera is the frame's, a light's in a shadow map.

#include "textures.glsl"
#ifdef CUSTOM_SURFACE
#include "customSurface.glsl"
#endif
#include "frame.glsl"
#include "draw.glsl"
#include "skinning.glsl"

#ifndef DEPTH_ONLY
#define VARYING out
#include "varyings.glsl"
#endif

invariant gl_Position; // the prepass and the lit pass meet at the same depth

void main() {
  const Instance instance = draw.instances.at[gl_InstanceIndex];
  const Vertex vertexIn = draw.vertices.at[gl_VertexIndex];
  vec4 position = vec4(vertexIn.position, 1.0);
#if !defined(DEPTH_ONLY) || defined(CUSTOM_SURFACE)
  vec3 normal = vertexIn.normal, tangent = vertexIn.tangent.xyz;
#endif
  if (instance.firstJoint >= 0) {
    const Skin skin = draw.skins.at[gl_VertexIndex];
    const mat3x4 joints = jointsOf(frame.joints, instance.firstJoint, skin);
    position.xyz = position * joints;
#if !defined(DEPTH_ONLY) || defined(CUSTOM_SURFACE)
    normal = vec4(normal, 0.0) * joints;
    tangent = vec4(tangent, 0.0) * joints;
#endif
  }
  vec3 world = (instance.model * position).xyz;
  vec2 uv = vertexIn.uv;
#if !defined(DEPTH_ONLY) || defined(CUSTOM_SURFACE)
  normal = normalize(instance.normal * normal);
#endif

#ifdef CUSTOM_HAS_VERTEX
  time = frame.time;
#ifdef CUSTOM_HAS_PARAMS
  params = CustomParams(draw.extra).data;
#endif
  VertexData data = VertexData(world, normal, uv, vertexIn.position);
  vertex(data);
  world = data.position;
  normal = normalize(data.normal);
  uv = data.uv;
#endif

  gl_Position = frame.viewProjection * vec4(world, 1.0);
#ifndef DEPTH_ONLY
  vPosition = world;
  vNormal = normal;
  vUv = uv;
  vTangent = vec4(mat3(instance.model) * tangent, vertexIn.tangent.w);
  vLightmapUv = vec2(0.0);
  if (instance.lightmap.w >= 0.0)
    vLightmapUv = draw.lightmapUvs.at[gl_VertexIndex] * instance.lightmap.z + instance.lightmap.xy;
  vInstance = gl_InstanceIndex;
#endif
}
