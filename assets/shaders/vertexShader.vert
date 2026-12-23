#version 330 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTex;

// Per-instance data, used when useInstancing == 1 (see Renderer::InstanceData)
layout(location = 3) in mat4 aInstanceModel;
layout(location = 7) in mat3 aInstanceNormal;
layout(location = 10) in vec4 aTangent; // xyz along +u, w the bitangent's sign
// Skinned models: up to four joints per vertex and their weights
layout(location = 11) in vec4 aJoints;
layout(location = 12) in vec4 aWeights;
// Where the instance's joints start in the joint buffer, -1 when it is not skinned
layout(location = 13) in int aJointOffset;

// Lightmaps: the vertex's place in its mesh's lightmap, and where that is (Lightmaps::surfaceOf)
layout(location = 14) in vec2 aLightmapUv;
layout(location = 15) in vec4 aInstanceLightmap;

uniform mat4 MVP;
uniform mat4 model;
uniform mat3 normalMatrix;
uniform mat4 view;
uniform mat4 projection;
uniform int useInstancing;
uniform vec4 lightmapPlace = vec4(0.0, 0.0, 0.0, -1.0); // the same for a draw that is not instanced
uniform int jointOffset = -1; // the same for a draw that is not instanced

// Skinning: the joints' matrices come from the joint buffer, three texels (the rows of an affine matrix) per joint
uniform samplerBuffer jointData;

mat4 skinMatrix(int firstJoint, vec4 joints, vec4 weights) {
    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
    for (int i = 0; i < 4; ++i) {
        int base = (firstJoint + int(joints[i])) * 3;
        r0 += weights[i] * texelFetch(jointData, base);
        r1 += weights[i] * texelFetch(jointData, base + 1);
        r2 += weights[i] * texelFetch(jointData, base + 2);
    }
    return transpose(mat4(r0, r1, r2, vec4(0.0, 0.0, 0.0, weights.x + weights.y + weights.z + weights.w)));
}

out vec3 FragPos;
out vec3 Normal;
out vec2 TexCoords;
out vec4 Tangent;
out vec2 LightmapUv;
#ifdef DECAL
// A decal (see decals.h): never instanced, so its own attributes are where an instance's would be
#define aDecalColor aInstanceLightmap
#define aDecalFade aInstanceModel[0]
uniform float decalTime;
out vec4 DecalColor;
out float DecalHeight; // in its box, from -0.5 to 0.5
#endif
flat out float LightmapCode;

#ifdef CUSTOM_SURFACE
// A custom surface shader (see docs/materials.md, "Custom surface shaders"): its code goes in at the marker, and vertex() moves
// the vertex after skinning and the model matrix, in world space
uniform float time; // seconds of game time
struct VertexData {
    vec3 position;      // world space; change it to move the vertex
    vec3 normal;        // world space
    vec2 uv;
    vec3 localPosition; // in the model's own space (read only)
};
//@CUSTOM_SURFACE_CODE
#endif

#ifdef IMPOSTOR
// A far model as one quad facing the camera (see impostors.h): no vertices of its own, only the instance's attributes
uniform vec3 viewPos;
uniform vec3 impostorCenter, impostorExtent; // the model's box: its middle and half its size
out vec3 ImpostorRay;               // from the camera to this point, in the model's space
flat out vec3 ImpostorEye;          // the camera, from the box's middle
flat out vec4 ImpostorViews[3];     // the pictures blended: the direction each was taken from, and its number
flat out vec3 ImpostorWeights;
flat out mat4 ImpostorModel;
flat out mat3 ImpostorNormal;

const float IMPOSTOR_LAST = 7.0; // Impostors::kViews - 1

// Impostors::viewDirection
vec3 impostorDirection(vec2 cell) {
    vec2 place = cell / IMPOSTOR_LAST * 2.0 - 1.0;
    vec2 side = vec2(place.x + place.y, place.x - place.y) * 0.5;
    return normalize(vec3(side.x, 1.0 - abs(side.x) - abs(side.y), side.y));
}

vec4 impostorView(vec2 cell) {
    cell = clamp(cell, vec2(0.0), vec2(IMPOSTOR_LAST));
    return vec4(impostorDirection(cell), cell.y * (IMPOSTOR_LAST + 1.0) + cell.x);
}

void main() {
    ImpostorModel = aInstanceModel;
    ImpostorNormal = aInstanceNormal;
    ImpostorEye = vec3(inverse(aInstanceModel) * vec4(viewPos, 1.0)) - impostorCenter;

    // The three pictures around where the camera is on the map (from below, the ones from the horizon)
    vec3 direction = normalize(ImpostorEye);
    vec3 upper = vec3(direction.x, max(direction.y, 0.0), direction.z);
    upper /= max(abs(upper.x) + upper.y + abs(upper.z), 1e-6);
    vec2 place = (vec2(upper.x + upper.z, upper.x - upper.z) * 0.5 + 0.5) * IMPOSTOR_LAST;
    vec2 cell = min(floor(place), vec2(IMPOSTOR_LAST - 1.0));
    vec2 part = place - cell;
    bool right = part.x > part.y;
    ImpostorViews[0] = impostorView(cell);
    ImpostorViews[1] = impostorView(cell + (right ? vec2(1.0, 0.0) : vec2(0.0, 1.0)));
    ImpostorViews[2] = impostorView(cell + vec2(1.0));
    ImpostorWeights = vec3(1.0 - max(part.x, part.y), abs(part.x - part.y), min(part.x, part.y));
    // A picture that hardly shows is left out, as reading one costs the same however little of it there is
    ImpostorWeights = max(ImpostorWeights - 0.1, 0.0);
    ImpostorWeights /= ImpostorWeights.x + ImpostorWeights.y + ImpostorWeights.z;

    vec3 side = vec3(direction.z, 0.0, -direction.x); // the same axes as the pictures'
    side = length(side) > 1e-4 ? normalize(side) : vec3(1.0, 0.0, 0.0);
    vec3 up = cross(direction, side);
    // A little larger than the box: the near half of it looks larger than its middle, where the quad is
    vec2 corner = vec2((gl_VertexID & 1) * 2 - 1, (gl_VertexID & 2) - 1) * 1.1;
    vec3 point = side * corner.x * dot(impostorExtent, abs(side)) + up * corner.y * dot(impostorExtent, abs(up));
    ImpostorRay = point - ImpostorEye;
    gl_Position = projection * view * (aInstanceModel * vec4(impostorCenter + point, 1.0));
}
#elif defined(TERRAIN)
// The ground (see terrainRenderer.h): a corner of a grid, lifted to its height
uniform sampler2D terrainHeights;
uniform vec4 terrainPlace; // the corner of the ground in the world (y where it is flat); a sample's spacing
uniform vec4 terrainEye;   // x and z of the eye, between them how far it is above or below it all; where detail begins to go
uniform vec3 terrainShape; // lowest to highest, samples to a side, levels of detail after the first

float detailAt(vec2 at) {
    vec2 world = terrainPlace.xz + at * terrainPlace.w;
    return clamp(log2(max(length(vec3(world - terrainEye.xz, terrainEye.y)), 1e-3) / terrainEye.w), 0.0, terrainShape.z);
}

void main() {
    // The square's corner in samples, and how many are between its corners
    vec2 at = aInstanceModel[0].xy + aPos.xz * aInstanceModel[0].z;
    // Where it is in the grid of its distance's level of detail, sliding into the next one's
    float level = floor(detailAt(at));
    float step = exp2(level);
    at = floor(at / step) * step;
    float slide = clamp((clamp(detailAt(at) - level, 0.0, 1.0) - 0.6) / 0.4, 0.0, 1.0);
    if (level < terrainShape.z)
        at = mix(at, floor(at / (step * 2.0)) * step * 2.0, slide);

    float height = textureLod(terrainHeights, (at + 0.5) / terrainShape.y, 0.0).r - 32768.0 / 65535.0;
    FragPos = vec3(terrainPlace.x + at.x * terrainPlace.w, terrainPlace.y + height * terrainShape.x,
                   terrainPlace.z + at.y * terrainPlace.w);
    Normal = vec3(0.0, 1.0, 0.0); // the fragment shader reads its own from the heights
    TexCoords = (at + 0.5) / terrainShape.y;
    Tangent = vec4(0.0);
    LightmapUv = vec2(0.0);
    LightmapCode = -1.0;
    gl_Position = projection * view * vec4(FragPos, 1.0);
}
#else
void main() {
    // Skinning: the vertex moved by its joints' matrices, in the model's space
    mat4 skin = mat4(1.0);
    int firstJoint = useInstancing == 1 ? aJointOffset : jointOffset;
    if (firstJoint >= 0)
        skin = skinMatrix(firstJoint, aJoints, aWeights);
    vec4 position = skin * vec4(aPos, 1.0);
    vec3 normal = mat3(skin) * aNormal;
    vec3 tangent = mat3(skin) * aTangent.xyz;

    if (useInstancing == 1) {
        FragPos = vec3(aInstanceModel * position);
        Normal = normalize(aInstanceNormal * normal);
        Tangent = vec4(mat3(aInstanceModel) * tangent, aTangent.w);
        gl_Position = projection * view * vec4(FragPos, 1.0);
    } else {
        FragPos = vec3(model * position);
        Normal = normalize(normalMatrix * normal);
        Tangent = vec4(mat3(model) * tangent, aTangent.w);
        gl_Position = MVP * position;
    }
#ifdef DECAL
    DecalColor = aDecalColor;
    if (aDecalFade.x > 0.0)
        DecalColor.a *= clamp((aDecalFade.x - decalTime) * aDecalFade.y, 0.0, 1.0);
    DecalHeight = aDecalFade.z;
    // Over the surface it is on: as deep as if it were a little nearer
    vec4 nearer = projection * vec4(vec3(view * vec4(FragPos, 1.0)) * 0.998, 1.0);
    gl_Position.z = nearer.z / nearer.w * gl_Position.w;
#endif
    TexCoords = aTex;
    vec4 place = useInstancing == 1 ? aInstanceLightmap : lightmapPlace;
    LightmapUv = aLightmapUv * place.z + place.xy;
    LightmapCode = place.w;

#ifdef CUSTOM_SURFACE
    VertexData vertexData;
    vertexData.position = FragPos;
    vertexData.normal = Normal;
    vertexData.uv = aTex;
    vertexData.localPosition = aPos;
#ifdef CUSTOM_HAS_VERTEX
    vertex(vertexData);
#endif
    FragPos = vertexData.position;
    Normal = normalize(vertexData.normal);
    TexCoords = vertexData.uv;
    gl_Position = projection * view * vec4(FragPos, 1.0);
#endif
}
#endif
