#version 460
// One triangle that covers the screen at the far plane (depth 1), so the sky shows only where nothing was drawn

layout(location = 0) noperspective out vec3 along; // the view direction, not normalized

layout(push_constant, scalar) uniform Push { mat4 inverseViewProjection; } push; // and what skybox.frag has after it

void main() {
  const vec2 ndc = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
  const vec4 far = push.inverseViewProjection * vec4(ndc, 1.0, 1.0);
  along = far.xyz / far.w; // w is the same all over the far plane, so this changes evenly across the screen
  gl_Position = vec4(ndc, 1.0, 1.0);
}
