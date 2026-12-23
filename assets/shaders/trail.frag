#version 460

layout(location = 0) in vec4 vColor;
layout(location = 1) in float vAcross;
layout(location = 0) out vec4 outColor;

void main() {
  // Strongest near the tip, thin toward the start, and no hard line at either side
  const float shape =
    mix(0.2, 1.0, vAcross) * smoothstep(0.0, 0.15, vAcross) * (1.0 - smoothstep(0.9, 1.0, vAcross));
  outColor = vec4(vColor.rgb, vColor.a * shape);
}
