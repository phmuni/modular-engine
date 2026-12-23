#version 460
// One triangle that covers the screen at the far plane (depth 1), so the sky shows only where nothing was drawn

layout(location = 0) out vec2 ndc;

void main() {
  ndc = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
  gl_Position = vec4(ndc, 1.0, 1.0);
}
