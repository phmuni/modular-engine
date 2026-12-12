#version 330 core
// Skybox: the view direction of each pixel looks up up to two equirectangular panoramas (or clear colors) and blends them.

in vec2 ndc;
out vec4 FragColor;

uniform sampler2D skyTexture;
uniform sampler2D skyTextureB;
uniform mat4 inverseViewProjection; // of the camera's rotation only: the sky does not move with the camera
uniform float intensity;
uniform float rotation; // radians around +Y
uniform float intensityB;
uniform float rotationB;
uniform int modeA; // 0 = clearColorA, 1 = skyTexture
uniform int modeB; // 0 = clearColorB, 1 = skyTextureB
uniform vec3 clearColorA;
uniform vec3 clearColorB;
uniform float skyBlend; // 0 = only slot A, 1 = only slot B
uniform int gammaCorrect;

const float PI = 3.14159265359;

vec3 samplePanorama(sampler2D tex, vec3 baseDir, float rot, float inten) {
    float c = cos(rot), s = sin(rot);
    vec3 dir = vec3(c * baseDir.x + s * baseDir.z, baseDir.y, -s * baseDir.x + c * baseDir.z);

    // Longitude 0 (the image's center column) looks down -Z; the top row looks up
    vec2 uv = vec2(atan(dir.x, -dir.z) / (2.0 * PI) + 0.5, asin(clamp(dir.y, -1.0, 1.0)) / PI + 0.5);

    // atan jumps from 1 to 0 at the back seam: without this the mip level there would be the smallest one, a line
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    dx.x -= round(dx.x);
    dy.x -= round(dy.x);
    vec3 color = textureGrad(tex, uv, dx, dy).rgb;

    if (gammaCorrect == 1)
        color = pow(color, vec3(2.2));
    return color * inten;
}

void main() {
    vec4 world = inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 baseDir = normalize(world.xyz / world.w);

    vec3 colorA = (modeA == 1) ? samplePanorama(skyTexture, baseDir, rotation, intensity) : clearColorA;
    if (skyBlend <= 0.0) {
        FragColor = vec4(colorA, 1.0);
        return;
    }
    vec3 colorB = (modeB == 1) ? samplePanorama(skyTextureB, baseDir, rotationB, intensityB) : clearColorB;
    FragColor = vec4(mix(colorA, colorB, skyBlend), 1.0);
}
