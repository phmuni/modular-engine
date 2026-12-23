#version 460
// The editor's and the launcher's windows (src/editor/imguiRenderer.h). Positions are in window units, from the top.

#include "textures.glsl"

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

struct WindowVertex {
  vec2 position;
  vec2 uv;
  uint color;
};
layout(buffer_reference, scalar) readonly buffer WindowVertices { WindowVertex at[]; };

layout(push_constant, scalar) uniform Push {
  WindowVertices vertices;
  vec2 origin;
  vec2 size; // of the window
  Texture picture;
} push;

void main() {
  const WindowVertex vertex = push.vertices.at[gl_VertexIndex];
  vUv = vertex.uv;
  vColor = unpackUnorm4x8(vertex.color);
  const vec2 place = (vertex.position - push.origin) / push.size;
  gl_Position = vec4(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0, 0.0, 1.0);
}
