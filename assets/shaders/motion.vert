#version 460
// What moved since the last frame, for the temporal antialiasing (see taa.h): the models drawn where they are, knowing
// where they were

#include "textures.glsl"
#ifdef CUSTOM_SURFACE
#include "customSurface.glsl"
#endif
#include "frame.glsl"
#include "draw.glsl"
#include "skinning.glsl"

layout(location = 0) out vec4 vNow;
layout(location = 1) out vec4 vBefore;

struct Before {
  mat4 model;
  int firstJoint; // in the last frame's joints; -1: the pose has not changed
};
layout(buffer_reference, scalar) readonly buffer BeforeList { Before at[]; };

struct MotionData {
  mat4 viewProjection;       // without the sub-pixel shift the scene was drawn with
  mat4 beforeViewProjection; // the last frame's
  JointList beforeJoints;
  BeforeList before; // for each instance
  uvec2 custom;      // the address of a surface shader's Params
  float beforeTime;
};
layout(buffer_reference, scalar) readonly buffer Motion { MotionData data; };
#define motion Motion(draw.extra).data

vec3 placed(mat4 model, mat3x4 joints, Vertex vertexIn, float now) {
  vec3 world = (model * vec4(vec4(vertexIn.position, 1.0) * joints, 1.0)).xyz;
#ifdef CUSTOM_HAS_VERTEX
  time = now;
  const vec3 normal = transpose(inverse(mat3(model))) * (vec4(vertexIn.normal, 0.0) * joints);
  VertexData data = VertexData(world, normal / max(length(normal), 1e-6), vertexIn.uv, vertexIn.position);
  vertex(data);
  world = data.position;
#endif
  return world;
}

void main() {
  const Instance instance = draw.instances.at[gl_InstanceIndex];
  const Before before = motion.before.at[gl_InstanceIndex];
  const Vertex vertexIn = draw.vertices.at[gl_VertexIndex];
#ifdef CUSTOM_HAS_PARAMS
  params = CustomParams(motion.custom).data;
#endif

  mat3x4 joints = mat3x4(1.0);
  if (instance.firstJoint >= 0) {
    const Skin skin = draw.skins.at[gl_VertexIndex];
    joints = jointsOf(frame.joints, instance.firstJoint, skin);
  }
  const vec3 now = placed(instance.model, joints, vertexIn, frame.time);
  if (before.firstJoint >= 0) {
    const Skin skin = draw.skins.at[gl_VertexIndex];
    joints = jointsOf(motion.beforeJoints, before.firstJoint, skin);
  }
  const vec3 then = placed(before.model, joints, vertexIn, motion.beforeTime);

  vNow = motion.viewProjection * vec4(now, 1.0);
  vBefore = motion.beforeViewProjection * vec4(then, 1.0);
  gl_Position = frame.viewProjection * vec4(now, 1.0);
}
