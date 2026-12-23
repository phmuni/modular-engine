#version 460
// Decals (see decals.h): pieces of the surfaces they are on, in the space of the model or of the world

#include "textures.glsl"
#include "frame.glsl"
#include "draw.glsl"
#include "skinning.glsl"
#define DECAL
#define VARYING out
#include "varyings.glsl"

struct DecalVertex {
  Vertex vertex;
  vec4 color;
  float end;       // when it is gone, 0: never
  float fadeSpeed; // 1 / how long it takes to fade
  float height;    // in its box, from -0.5 to 0.5
  vec2 lightmapUv;
  Skin skin;
};
layout(buffer_reference, scalar) readonly buffer DecalVertices { DecalVertex at[]; };

void main() {
  const Instance instance = draw.instances.at[gl_InstanceIndex];
  const DecalVertex decal = DecalVertices(draw.extra).at[gl_VertexIndex];
  vec4 position = vec4(decal.vertex.position, 1.0);
  vec3 normal = decal.vertex.normal, tangent = decal.vertex.tangent.xyz;
  if (instance.firstJoint >= 0) {
    const mat3x4 joints = jointsOf(frame.joints, instance.firstJoint, decal.skin);
    position.xyz = position * joints;
    normal = vec4(normal, 0.0) * joints;
    tangent = vec4(tangent, 0.0) * joints;
  }
  vPosition = (instance.model * position).xyz;
  vNormal = normalize(instance.normal * normal);
  vUv = decal.vertex.uv;
  vTangent = vec4(mat3(instance.model) * tangent, decal.vertex.tangent.w);
  vLightmapUv = decal.lightmapUv * instance.lightmap.z + instance.lightmap.xy;
  vInstance = gl_InstanceIndex;
  vDecalColor = decal.color;
  if (decal.end > 0.0)
    vDecalColor.a *= clamp((decal.end - frame.time) * decal.fadeSpeed, 0.0, 1.0);
  vDecalHeight = decal.height;

  // Over the surface it is on: as deep as if it were a little nearer
  const vec4 seen = frame.view * vec4(vPosition, 1.0);
  const vec4 nearer = frame.projection * vec4(seen.xyz * 0.998, 1.0);
  gl_Position = frame.projection * seen;
  gl_Position.z = nearer.z / nearer.w * gl_Position.w;
}
