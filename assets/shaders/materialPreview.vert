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

#ifdef CUSTOM_SURFACE
// A custom shader's vertex() (as in vertexShader.vert); the sphere is at the origin, so its space is the world's
uniform float time;
struct VertexData {
    vec3 position;
    vec3 normal;
    vec2 uv;
    vec3 localPosition;
};
//@CUSTOM_SURFACE_CODE
#endif

void main() {
    FragPos = aPos;
    Normal = aNormal;
    TexCoords = aTexCoords;
    Tangent = aTangent;
#ifdef CUSTOM_HAS_VERTEX
    VertexData vertexData;
    vertexData.position = aPos;
    vertexData.normal = aNormal;
    vertexData.uv = aTexCoords;
    vertexData.localPosition = aPos;
    vertex(vertexData);
    FragPos = vertexData.position;
    Normal = normalize(vertexData.normal);
    TexCoords = vertexData.uv;
#endif
    gl_Position = viewProjection * vec4(FragPos, 1.0);
}
