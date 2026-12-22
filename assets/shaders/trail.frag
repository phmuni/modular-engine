#version 330 core

in vec4 TrailColor;
in float Across;
out vec4 FragColor;

void main() {
    // Strongest near the tip, thin toward the start, and no hard line at either side
    float shape = mix(0.2, 1.0, Across) * smoothstep(0.0, 0.15, Across) * (1.0 - smoothstep(0.9, 1.0, Across));
    FragColor = vec4(TrailColor.rgb, TrailColor.a * shape);
}
