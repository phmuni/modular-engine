#version 410 core
// Shows the SSR result alone (reflected radiance times confidence) over the Game view for tuning in the editor.

in vec2 TexCoords;
out vec4 FragColor;

uniform sampler2D ssrTexture;

void main() {
    vec4 ssr = texture(ssrTexture, TexCoords);
    vec3 color = max(ssr.rgb * ssr.a, vec3(0.0));
    // Simple Reinhard tone map and sRGB curve so HDR reflected radiance is readable
    color = color / (vec3(1.0) + color);
    color = pow(color, vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
