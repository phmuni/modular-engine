#version 460
// One triangle that covers the screen, with where its pixels' rays begin and end, for the infinite grid

layout(location = 0) out vec3 vNear;
layout(location = 1) out vec3 vFar;
layout(location = 2) flat out vec2 vDepths; // how far from the camera both are

layout(push_constant, scalar) uniform Push {
  mat4 inverseViewProjection;
  vec3 eye;
  int gammaCorrect;
} push;

void main() {
  const vec2 ndc = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
  const vec4 near = push.inverseViewProjection * vec4(ndc, 0.0, 1.0);
  const vec4 far = push.inverseViewProjection * vec4(ndc, 1.0, 1.0);
  vNear = near.xyz / near.w;
  vFar = far.xyz / far.w;
  vDepths = 1.0 / vec2(near.w, far.w);
  gl_Position = vec4(ndc, 0.0, 1.0);
}
