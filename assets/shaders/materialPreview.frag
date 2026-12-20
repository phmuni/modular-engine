#version 410 core
// The editor's material preview (materialPreview.h): the material's textures and values read as fragmentShader.frag
// reads them, lit by a fixed studio (two lights and a soft gradient around), so a preview looks the same in any scene.
// A custom shader's surface() and vertex() run in the CUSTOM_SURFACE variant (MaterialPreview compiles one per file).
in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoords;
in vec4 Tangent;

out vec4 FragColor;

uniform sampler2D diffuseMap;
uniform sampler2D metallicRoughnessMap; // G = roughness, B = metallic
uniform sampler2D normalMap;
uniform sampler2D occlusionMap;
uniform sampler2D emissionMap;
uniform int useNormalMap;
uniform int useSolidDiffuseColor;
uniform vec3 solidDiffuseColor;
uniform vec4 baseColorFactor;
uniform float metallicFactor;
uniform float roughnessFactor;
uniform float occlusionStrength;
uniform vec3 emissionColor;
uniform float emissionStrength;
uniform int unlit;
uniform float alphaCutoff; // below 0: not cut out
uniform int blend;         // transparent: its alpha goes out, over the panel behind
uniform vec3 viewPos;

const float PI = 3.14159265;

#ifdef CUSTOM_SURFACE
// What fragmentShader.frag gives a custom shader's surface() (cutBelow is a plain cut here)
void cutBelow(float value, float threshold) {
    if (value < threshold)
        discard;
}
uniform float time;
struct Surface {
    vec3 albedo;
    float alpha;
    vec3 emission;
    float metallic;
    float roughness;
    float occlusion;
    float refraction;
    vec3 normal;
    vec2 uv;
    vec3 worldPos;
    vec3 viewDir;
};
//@CUSTOM_SURFACE_CODE
#endif

vec3 toLinear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }

// The studio around: a bright top, a darker floor, and a wide soft box behind the camera's left for metals to show
vec3 studio(vec3 dir, float blur) {
    float up = dir.y * 0.5 + 0.5;
    vec3 sharp = mix(vec3(0.10, 0.10, 0.11), vec3(0.85, 0.88, 0.95), smoothstep(0.35, 0.75, up));
    float box = smoothstep(0.75, 0.95, dot(dir, normalize(vec3(-0.6, 0.45, 0.65))));
    sharp += vec3(2.5) * box;
    vec3 soft = mix(vec3(0.16, 0.16, 0.17), vec3(0.6, 0.62, 0.68), up);
    return mix(sharp, soft, blur);
}

vec2 environmentBrdf(float roughness, float NdotV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

vec3 directLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0) {
    vec3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * d * d);
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float G = (NdotV / (NdotV * (1.0 - k) + k)) * (NdotL / (NdotL * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(H, V), 0.0), 5.0);
    vec3 specular = D * G * F / (4.0 * NdotV * NdotL + 1e-4);
    vec3 diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
    return (diffuse + specular) * radiance * NdotL;
}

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

void main() {
    vec4 diffuseTexel = texture(diffuseMap, TexCoords);
    vec3 mr = texture(metallicRoughnessMap, TexCoords).rgb;
    float metallic = clamp(metallicFactor * mr.b, 0.0, 1.0);
    float roughness = clamp(roughnessFactor * mr.g, 0.04, 1.0);
    float occlusion = 1.0 + occlusionStrength * (texture(occlusionMap, TexCoords).r - 1.0);
    vec4 base = useSolidDiffuseColor == 1 ? vec4(solidDiffuseColor, 1.0) : diffuseTexel * vec4(baseColorFactor.rgb, 1.0);
    base.a *= baseColorFactor.a;
    if (alphaCutoff >= 0.0 && base.a < alphaCutoff)
        discard;
    vec3 emission = toLinear(emissionColor) * emissionStrength * toLinear(texture(emissionMap, TexCoords).rgb);

    vec3 N = normalize(Normal);
    vec2 normalTexel = texture(normalMap, TexCoords).rg * 2.0 - 1.0;
    if (useNormalMap == 1) {
        vec3 tangent = normalize(Tangent.xyz - N * dot(N, Tangent.xyz));
        vec3 bitangent = cross(N, tangent) * Tangent.w;
        vec3 mapped = vec3(normalTexel, sqrt(max(1.0 - dot(normalTexel, normalTexel), 0.0)));
        N = normalize(mat3(tangent, bitangent, N) * mapped);
    }
    vec3 V = normalize(viewPos - FragPos);
#ifdef CUSTOM_HAS_SURFACE
    Surface surf;
    surf.albedo = base.rgb;
    surf.alpha = base.a;
    surf.emission = vec3(0.0);
    surf.metallic = metallic;
    surf.roughness = roughness;
    surf.occlusion = occlusion;
    surf.refraction = 0.0;
    surf.normal = N;
    surf.uv = TexCoords;
    surf.worldPos = FragPos;
    surf.viewDir = V;
    surface(surf);
    base = vec4(surf.albedo, surf.alpha);
    N = normalize(surf.normal);
    metallic = clamp(surf.metallic, 0.0, 1.0);
    roughness = clamp(surf.roughness, 0.04, 1.0);
    occlusion = clamp(surf.occlusion, 0.0, 1.0);
    emission += toLinear(surf.emission);
#endif
    vec3 albedo = toLinear(base.rgb);

    vec3 color;
    if (unlit == 1) {
        color = albedo + emission;
    } else {
        vec3 F0 = mix(vec3(0.04), albedo, metallic);
        color = directLight(N, V, normalize(vec3(-0.5, 0.8, 0.6)), vec3(2.6, 2.5, 2.35), albedo, metallic, roughness, F0);
        color += directLight(N, V, normalize(vec3(0.8, 0.2, -0.6)), vec3(0.9, 1.0, 1.2), albedo, metallic, roughness, F0);
        float NdotV = max(dot(N, V), 1e-4);
        vec2 brdf = environmentBrdf(roughness, NdotV);
        vec3 diffuseAmbient = albedo * (1.0 - metallic) * studio(N, 1.0);
        vec3 specularAmbient = studio(reflect(-V, N), roughness) * (F0 * brdf.x + brdf.y);
        color += (diffuseAmbient + specularAmbient) * occlusion + emission;
    }
    color = pow(neutralTonemap(max(color, vec3(0.0))), vec3(1.0 / 2.2));
    FragColor = vec4(color, blend == 1 ? base.a : 1.0);
}
