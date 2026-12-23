#version 460
// A soft disc

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vCorner;
layout(location = 0) out vec4 outColor;

void main() {
  const float away = length(vCorner);
  if (away > 1.0)
    discard;
  outColor = vec4(vColor.rgb, vColor.a * smoothstep(1.0, 0.4, away));
}
