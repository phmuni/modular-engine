#version 330 core
// The volumetric fog's picture (made by fragmentShader.frag's VOLUMETRIC_FOG) blurred at its own half size, to average
// out the 4x4 pattern its steps start with, then brought to the scene's size. Both keep to what is as far away, so
// that the fog of what is behind does not spill over edges.

in vec2 TexCoords;
out vec4 FragColor; // what the fog adds; alpha: how much of the scene it leaves

uniform sampler2D fogTexture;
uniform sampler2D fogDepth;   // how deep each pixel of it is
uniform sampler2D sceneDepth; // at the scene's size
uniform vec4 projInfo;        // see ssao.frag
uniform int toScene;

float viewDepth(float depth) { return projInfo.w / (depth * 2.0 - 1.0 + projInfo.z); }

void main() {
    ivec2 size = textureSize(fogTexture, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float z;
    ivec2 first;
    int across;
    vec2 part = vec2(0.0);
    if (toScene == 1) {
        z = viewDepth(texelFetch(sceneDepth, pixel, 0).r);
        vec2 at = gl_FragCoord.xy * 0.5 - 0.5; // the four around
        first = ivec2(floor(at));
        part = at - vec2(first);
        across = 2;
    } else {
        z = texelFetch(fogDepth, pixel, 0).r;
        first = pixel - 1;
        across = 4;
    }
    float tolerance = 0.05 * abs(z) + 0.05;

    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int y = 0; y < across; ++y) {
        for (int x = 0; x < across; ++x) {
            ivec2 tap = clamp(first + ivec2(x, y), ivec2(0), size - 1);
            float weight = 1.0;
            if (toScene == 1)
                weight = (x == 0 ? 1.0 - part.x : part.x) * (y == 0 ? 1.0 - part.y : part.y) + 1e-3;
            float apart = (texelFetch(fogDepth, tap, 0).r - z) / tolerance;
            weight *= exp(-apart * apart) + 1e-4;
            sum += texelFetch(fogTexture, tap, 0) * weight;
            weights += weight;
        }
    }
    FragColor = sum / weights;
}
