#version 460

#include "ui.glsl"

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out noperspective vec2 vPlace; // on the whole UI, for the clip

void main() {
  const UiVertex vertex = push.vertices.at[gl_VertexIndex];
  vUv = vertex.uv;
  vColor = unpackUnorm4x8(vertex.color);
  gl_Position = push.toClip * vec4(vertex.position + push.move, 0.0, 1.0);
  vPlace = gl_Position.xy / gl_Position.w * 0.5 + 0.5;
}
