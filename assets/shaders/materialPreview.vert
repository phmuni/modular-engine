#version 410 core
// The editor's material preview: a sphere in a fixed studio light (materialPreview.h)
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoords;
layout(location = 3) in vec4 aTangent;

uniform mat4 viewProjection;

out vec3 FragPos;
out vec3 Normal;
out vec2 TexCoords;
out vec4 Tangent;

void main() {
    FragPos = aPos;
    Normal = aNormal;
    TexCoords = aTexCoords;
    Tangent = aTangent;
    gl_Position = viewProjection * vec4(aPos, 1.0);
}
