#version 330 core
// Fullscreen triangle that unprojects near and far points for the infinite XZ editor grid

uniform mat4 inverseViewProjection;

out vec3 nearPoint;
out vec3 farPoint;

void main() {
    vec2 ndc = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    vec4 nearH = inverseViewProjection * vec4(ndc, -1.0, 1.0);
    vec4 farH  = inverseViewProjection * vec4(ndc,  1.0, 1.0);
    nearPoint = nearH.xyz / nearH.w;
    farPoint  = farH.xyz  / farH.w;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
