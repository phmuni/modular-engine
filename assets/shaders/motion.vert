#version 330 core
// What moved since the last frame, for the temporal antialiasing (see taa.h): the models drawn where they are, knowing
// where they were. The instance attributes of vertexShader.vert carry other things here, as there are none to spare.

layout(location = 0) in vec3 aPos;
layout(location = 3) in mat4 aInstanceModel;
layout(location = 7) in mat3 aBeforeAxes;     // the last frame's model matrix: its axes
layout(location = 11) in vec4 aJoints;
layout(location = 12) in vec4 aWeights;
layout(location = 13) in int aJointOffset;
layout(location = 15) in vec4 aBeforePlace;   // and its position; w: where the last frame's joints start, -1 for none

uniform mat4 drawnViewProjection;  // what the scene was drawn with, its sub-pixel shift included
uniform mat4 viewProjection;       // without it
uniform mat4 beforeViewProjection; // the last frame's, without it
uniform samplerBuffer jointData;
uniform samplerBuffer beforeJointData;

out vec4 Now;
out vec4 Before;

vec4 skinned(samplerBuffer joints, int firstJoint, vec4 position) {
    if (firstJoint < 0)
        return position;
    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
    for (int i = 0; i < 4; ++i) {
        int base = (firstJoint + int(aJoints[i])) * 3;
        r0 += aWeights[i] * texelFetch(joints, base);
        r1 += aWeights[i] * texelFetch(joints, base + 1);
        r2 += aWeights[i] * texelFetch(joints, base + 2);
    }
    return vec4(dot(r0, position), dot(r1, position), dot(r2, position),
                aWeights.x + aWeights.y + aWeights.z + aWeights.w);
}

void main() {
    vec4 local = vec4(aPos, 1.0);
    vec4 now = skinned(jointData, aJointOffset, local);
    int beforeOffset = int(aBeforePlace.w);
    vec4 before = beforeOffset >= 0 ? skinned(beforeJointData, beforeOffset, local) : now;

    vec4 world = vec4(vec3(aInstanceModel * now), 1.0);
    vec4 beforeWorld = vec4(aBeforeAxes * before.xyz + aBeforePlace.xyz * before.w, 1.0);
    Now = viewProjection * world;
    Before = beforeViewProjection * beforeWorld;
    gl_Position = drawnViewProjection * world;
}
