#version 330 core
// The HDR scene, tone mapped and converted for display. Particles then draw on top in display space, where their
// colors were tuned, and composite.frag adds the bloom.

in vec2 TexCoords;
out vec4 FragColor;

uniform sampler2D sceneTexture;
// With gamma-correct lighting the scene is linear: compress its highlights into range, then encode for display.
// Without it (the old look), the scene is already display values and only gets clamped.
uniform int gammaCorrect;
// Straight onto the screen, with nothing drawn on top: the bloom too, as composite.frag adds it
uniform sampler2D bloomTexture;
uniform int bloomEnabled;
uniform float bloomStrength;
uniform float sharpening; // 0 (none) to 1

// The highlight roll-off of Khronos PBR Neutral: colors below startCompression pass unchanged, so scenes keep their
// look, and brighter light compresses smoothly (keeping its hue) instead of clipping to flat white. Its toe, which
// darkens the shadows of brightly exposed scenes, is left out: this engine's scenes are mostly dim.
vec3 neutralTonemap(vec3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression)
        return color;
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3(newPeak), g);
}

vec3 displayed(vec3 color) {
    if (gammaCorrect == 1)
        color = pow(neutralTonemap(max(color, vec3(0.0))), vec3(1.0 / 2.2));
    return clamp(color, 0.0, 1.0);
}

vec3 displayedAt(ivec2 pixel) {
    return displayed(texelFetch(sceneTexture, clamp(pixel, ivec2(0), textureSize(sceneTexture, 0) - 1), 0).rgb);
}

// Away from the four pixels around it, as far as no color leaves the range they and it span with black and white (the
// limits of AMD's RCAS, see fsrRcas.frag): what is nearly flat or already sharp gains little
vec3 sharpened(vec3 color) {
    ivec2 pixel = ivec2(TexCoords * vec2(textureSize(sceneTexture, 0)));
    vec3 a = displayedAt(pixel + ivec2(1, 0)), b = displayedAt(pixel - ivec2(1, 0));
    vec3 c = displayedAt(pixel + ivec2(0, 1)), d = displayedAt(pixel - ivec2(0, 1));
    vec3 low = min(min(a, b), min(c, d)), high = max(max(a, b), max(c, d));
    vec3 toBlack = min(low, color) / max(4.0 * high, vec3(1e-4));
    vec3 toWhite = (1.0 - max(high, color)) / max(4.0 - 4.0 * low, vec3(1e-4));
    vec3 room = min(toBlack, toWhite);
    float lobe = clamp(min(room.r, min(room.g, room.b)), 0.0, 0.1875) * sharpening;
    return clamp((color - lobe * (a + b + c + d)) / (1.0 - 4.0 * lobe), 0.0, 1.0);
}

void main() {
    vec3 color = displayed(texture(sceneTexture, TexCoords).rgb);
    if (sharpening > 0.0)
        color = sharpened(color);
    if (bloomEnabled == 1) {
        vec3 bloom = texture(bloomTexture, TexCoords).rgb * bloomStrength;
        color = gammaCorrect == 1 ? pow(pow(color, vec3(2.2)) + bloom, vec3(1.0 / 2.2)) : color + bloom;
    }
    FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
