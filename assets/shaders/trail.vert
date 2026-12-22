#version 330 core

// The ribbon of a Trail (see TrailSystem), drawn where particles are: after tone mapping, over the scene
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 2) in float aAcross; // 0 at the edge's start, 1 at its tip

uniform mat4 view;
uniform mat4 projection;

// The scene's fog and volumetric fog: like particles (vertexParticle.vert), a trail fades out with them
uniform int fogMode; // 0 off, 1 linear, 2 exponential
uniform float fogStart;
uniform float fogFinish;
uniform float fogDensity;
uniform vec4 airShape; // density (0: none), the height it starts to thin above, how fast, how far it is drawn
uniform vec3 viewPos;

out vec4 TrailColor;
out float Across;

void main() {
    vec4 eyePos = view * vec4(aPos, 1.0);
    float fade = 1.0;
    if (fogMode != 0) {
        float dist = length(eyePos.xyz);
        float fog = fogMode == 1 ? clamp((dist - fogStart) / (fogFinish - fogStart), 0.0, 1.0)
                                 : 1.0 - exp(-dist * dist * fogDensity * fogDensity);
        fade = 1.0 - fog;
    }
    if (airShape.x > 0.0) {
        vec3 path = aPos - viewPos;
        float dist = length(path);
        path *= min(dist, airShape.w) / max(dist, 1e-4);
        float thickness = 0.0;
        for (int i = 0; i < 8; ++i)
            thickness += exp(-airShape.z * max(viewPos.y + path.y * (float(i) + 0.5) / 8.0 - airShape.y, 0.0));
        fade *= exp(-airShape.x * length(path) * thickness / 8.0);
    }
    TrailColor = vec4(aColor.rgb, aColor.a * fade);
    Across = aAcross;
    gl_Position = projection * eyePos;
}
