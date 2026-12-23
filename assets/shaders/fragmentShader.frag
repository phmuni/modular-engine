#version 410 core
#ifdef IMPOSTOR_CAPTURE
// The pictures of a model for its impostor (see impostors.h), in place of the lit image
layout(location = 0) out vec4 FragColor;        // base color
layout(location = 1) out vec4 CaptureSurface;   // normal, how near the camera
layout(location = 2) out vec4 CaptureMaterial;  // roughness, metallic, occlusion
layout(location = 3) out vec4 CaptureEmission;
uniform vec4 captureDepth;
uniform float captureEmission; // 1 over the brightest
#elif defined(VOLUMETRIC_FOG)
layout(location = 0) out vec4 FragColor; // the light the fog adds; alpha: how much of what is behind it is seen
layout(location = 1) out float FogDepth; // how deep the pixel is, for the blur
#else
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 PrepassSurface; // depth prepass with SSR: RG oct view normal, B roughness, A 1 if lit
#endif

// PBR metallic-roughness (glTF): the base color is `diffuse`, times baseColorFactor below
struct Material {
    sampler2D diffuse;
    sampler2D metallicRoughness; // G = roughness, B = metallic; white (so the factors alone decide) when a material has none
    sampler2D normal; // tangent-space normal map (BC5 or RGB); only X and Y are read
    sampler2D emission;
    sampler2D occlusionMap; // R = ambient occlusion; white when a material has none
    float metallic;  // multiplies the map's B
    float roughness; // multiplies the map's G
    float occlusionStrength;
    vec3 emissionColor;
    float emissionStrength;
}; 

struct Light {
    vec3 position;
    float range;     // point and spot: where the attenuation window reaches 0 (Light::range)
    vec3 direction;
    vec3 color;
    float intensity;
    float cutOff;
    float outerCutOff;
    int type;        // 0 directional, 1 point, 2 spot
    int shadowSlot;  // point shadow cube map, -1 for none
    float shadowFar; // its far plane (Light::shadowRange)
    int mask;        // its baked shadows: which lightmap * 4 + the channel, -1 for none
};

#ifdef IMPOSTOR
// A far model as a quad: what it is like at this pixel comes from its pictures (readImpostor), and fills in these
in vec3 ImpostorRay;
flat in vec3 ImpostorEye;
flat in vec4 ImpostorViews[3];
flat in vec3 ImpostorWeights;
flat in mat4 ImpostorModel;
flat in mat3 ImpostorNormal;
uniform vec3 impostorCenter, impostorExtent;
vec3 FragPos;
vec3 Normal;
const vec2 LightmapUv = vec2(0.0);
uniform float LightmapCode; // -1
#elif defined(VOLUMETRIC_FOG)
// Not a surface: the air in front of one (see volumetricFog.h). FragPos is where in it
in vec2 TexCoords;
vec3 FragPos;
vec3 Normal;
const vec4 Tangent = vec4(0.0);
const vec2 LightmapUv = vec2(0.0);
const float LightmapCode = -1.0;
#else
in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoords;
in vec4 Tangent;
in vec2 LightmapUv;
flat in float LightmapCode; // which lightmap * 4096 + the page's first layer; -1: none
#endif
#ifdef DECAL
in vec4 DecalColor;
in float DecalHeight; // in its box, from -0.5 to 0.5
uniform int decalMultiply;
#endif

uniform vec3 viewPos;
uniform Material material;
uniform int numLights; // lights in the scene (0: the scene is lit by a plain ambient)
// How much of that plain ambient is left when the only light is the sun an area adds (1 - its weight), so walking into
// or out of the area fades between the two instead of switching
uniform float noLightBlend;

// Lights, in uniform blocks (see clusteredLights.h; the sizes are defines). Directional lights are always applied; point
// and spot lights come from the pixel's cluster: the grid has per cluster (offset into the index list << 9) | count, and
// the list holds each cluster's light indices as bytes, 4 to a uint. A light is 5 vec4, see GpuLight.
layout(std140) uniform DirectionalLights { vec4 directionalData[MAX_DIRECTIONAL_LIGHTS * 5]; };
layout(std140) uniform PointLights { vec4 lightData[MAX_CLUSTER_LIGHTS * 5]; };
layout(std140) uniform ClusterGrid { uvec4 clusterGrid[CLUSTER_GRID_X * CLUSTER_GRID_Y * CLUSTER_GRID_Z / 4]; };
// The index list continues from block to block (CLUSTER_INDEX_BLOCKS of them, up to 8)
layout(std140) uniform ClusterIndices0 { uvec4 clusterIndices0[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#if CLUSTER_INDEX_BLOCKS > 1
layout(std140) uniform ClusterIndices1 { uvec4 clusterIndices1[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 2
layout(std140) uniform ClusterIndices2 { uvec4 clusterIndices2[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 3
layout(std140) uniform ClusterIndices3 { uvec4 clusterIndices3[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 4
layout(std140) uniform ClusterIndices4 { uvec4 clusterIndices4[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 5
layout(std140) uniform ClusterIndices5 { uvec4 clusterIndices5[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 6
layout(std140) uniform ClusterIndices6 { uvec4 clusterIndices6[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
#if CLUSTER_INDEX_BLOCKS > 7
layout(std140) uniform ClusterIndices7 { uvec4 clusterIndices7[CLUSTER_INDEX_BLOCK_UINTS / 4]; };
#endif
uniform int directionalCount;
uniform vec2 clusterTileScale; // grid tiles per pixel
uniform vec2 clusterZ;         // log2(view depth) * x + y is the depth slice
#ifdef NO_BAKED
// For a scene with no lightmaps, light probes or cubemaps: compiled without what reads them
const int lightHeatMap = 0, probeCount = 0, lightVolumeCount = 0;
#else
uniform int lightHeatMap;      // debug: color the scene by how many lights its cluster has
#endif

// Sun shadow: cascades fitted to the view (EngineConfig::SHADOW_CASCADES layers), compared and filtered in hardware
uniform sampler2DArrayShadow shadowMap;
uniform mat4 cascadeMatrices[4];
uniform float cascadeSplits[4]; // where each cascade ends, as distance along viewForward
uniform float cascadeTexels[4]; // world size of one texel in each cascade
uniform int cascadeCount;
uniform vec3 viewForward;

// Point light shadows: one cube map array, a cube per slot (EngineConfig::MAX_POINT_SHADOWS)
uniform samplerCubeArrayShadow pointShadowMaps;
uniform float pointShadowTexel; // one texel of a cube face at distance 1 (2 / POINT_SHADOW_SIZE)
// Image-based lighting (see ibl.h): the sky as diffuse light and reflections. iblMode 0 is none, 1 one color from every
// direction (iblColor), 2 the sky's image (its diffuse light from layer 0, mip level 2 of probeCubes below, its
// reflections from layer 1), times iblColor (the sky's intensity and the environment's).
uniform int iblMode;
uniform vec3 iblColor;
uniform float iblRotation; // radians around +Y: the panorama's rotation, applied to the lookup vectors
uniform int iblModeB;      // second sky slot (layers 2/3 of probeCubes) when blending across areas
uniform vec3 iblColorB;
uniform float iblRotationB;
uniform float skyBlend;    // 0 = only slot A, 1 = only slot B
uniform float iblMaxLod;   // the pre-filtered maps' last mip level: roughness 1
#ifndef ANALYTIC_BRDF
uniform sampler2D iblBrdf; // split-sum scale and bias by (NdotV, roughness)
#endif
// Reflection probes (reflectionProbes.h): up to 4 whose boxes overlap what is drawn, picked on the CPU per draw. Each
// brings its box, its diffuse light as spherical harmonics and a layer of the cube map array (reflections, pre-filtered
// like the sky's). Inside a box a probe replaces the sky, fading in over its blend distance from the box's edges.
#ifndef NO_BAKED
uniform int probeCount;
#endif
uniform vec3 probeCenter[4];
uniform vec3 probeMin[4];
uniform vec3 probeMax[4];
uniform vec4 probeInfo[4]; // x blend distance, y intensity, z layer in probeCubes, w 1 when reflections follow the box
uniform vec3 probeSh[36];  // 9 per probe
uniform samplerCubeArray probeCubes; // layers 0 and 1: the sky's irradiance (32 across, at mip level 2) and reflections, then the probes
// Baked light probes (lightProbes.h): grids of points with the light reaching them, which take the place of the sky's
// and the cubemaps' diffuse light inside their boxes. Up to 8 volumes, the smallest first.
#ifndef NO_BAKED
uniform int lightVolumeCount;
#endif
uniform vec4 lightVolumeMin[8];  // xyz the box's corner, w blend distance
uniform vec4 lightVolumeMax[8];  // xyz the other corner, w intensity
uniform vec4 lightVolumeGrid[8]; // xyz points along each axis, w the volume's first layer in the texture
uniform vec3 lightVolumeTexel;   // 1 / the texture's size
uniform vec4 lightVolumeFlickers[32]; // 4 per volume, of its lights that flicker: rgb color * brightness now, w 1 if there is one
uniform sampler3D lightVolumes;
// Lightmaps (lightmaps.h): the baked light of static surfaces
uniform sampler2DArray lightmaps;
uniform vec4 lightmapInfo[8]; // x intensity, y its first in lightFlickers, z a page's first layer of flickering light, w how many
uniform vec4 lightFlickers[16]; // 64 floats: how bright each light that flickers is now
uniform int useShadows;
uniform float opacity;
uniform int useNormalMap;

// Height map (parallax occlusion mapping): the material's surface seen with depth, white high and black heightScale
// (in texture coordinates) below it. Only the standard shader of plain opaque and blended surfaces: custom shaders,
// cutouts, decals, terrain and impostors leave it out (a custom shader's textures would pass the 16 a stage may use;
// a cutout would no longer match its depth prepass)
#if !defined(CUSTOM_SURFACE) && !defined(ALPHA_MASK) && !defined(DECAL) && !defined(TERRAIN) && !defined(IMPOSTOR) && !defined(IMPOSTOR_CAPTURE) && !defined(VOLUMETRIC_FOG)
#define PARALLAX
uniform sampler2D heightMap;
uniform float heightScale; // 0: no height map
#endif
uniform int useSolidDiffuseColor;
uniform vec3 solidDiffuseColor;

// glTF-style material inputs (see AlphaMode)
uniform vec4 baseColorFactor; // tints the diffuse texture; alpha multiplies its alpha
uniform int alphaMode;        // 0 opaque, 1 mask, 2 blend
uniform float alphaCutoff;
uniform int doubleSided;
uniform int unlit; // KHR_materials_unlit: base color only, no lights or shadows
uniform float materialRefraction; // 0..1 refraction strength for transparent materials

// Colors (textures, solid colors, light colors) are authored in sRGB. With gammaCorrect, lighting is computed on
// linear values, which keeps midtones and light falloff from looking too dark. The output is HDR: the composite pass
// (composite.frag) tone maps it and converts it for display.
uniform int gammaCorrect;

// The scene's environment (the Skybox component), already in the space the scene target is in: light added to
// everything lit, and fog that blends toward the sky's color with distance. fogMode 0 skips the fog.
uniform vec3 sceneAmbient;
uniform int fogMode; // 0 off, 1 linear, 2 exponential
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogFinish;
uniform float fogDensity;

uniform float textureBias; // how much sharper a version of the textures to read (below 0), for TAA, which smooths them

#ifdef TRANSPARENT_SSR
// Transparent SSR / refraction: reuses units 14 and 15 (transparent draws never sample AO or opaque SSR).
#ifndef NO_SSR
uniform sampler2D opaqueColorTexture; // single-sample HDR copy of opaque + sky + decals
uniform sampler2D opaqueDepthTexture; // opaque depth prepass
uniform int useTransparentSsr;
uniform int useRefraction;
uniform vec4 ssrProjInfo;             // 1 / P[0][0], 1 / P[1][1], P[2][2], P[3][2]
uniform vec2 ssrTexel;                // 1 / render size
uniform float ssrMaxDistance;
uniform float ssrThickness;
uniform float ssrMaxRoughness;
uniform float ssrIntensity;
uniform float ssrNearPlane;
uniform mat4 ssrView;
uniform mat4 ssrProjection;
uniform mat3 ssrViewNormal;
#endif
#else
// Ambient occlusion (see ssao.h): darkens the ambient light only, never a direct light or emission. Off (useAmbientOcclusion
// 0) for the transparent pass and when SSAO is off, which leaves the ambient exactly as it was.
uniform sampler2D aoTexture; // the AO and the depth it was found at, at the render size or at half of it
uniform int useAmbientOcclusion;
uniform vec2 aoTexel; // 1 / the render size

// The AO here: of the four around the pixel, those at its own depth, so that it does not cross edges
float ambientOcclusion()
{
    if (useAmbientOcclusion != 1)
        return 1.0;
    vec2 size = vec2(textureSize(aoTexture, 0));
    vec2 at = gl_FragCoord.xy * aoTexel * size - 0.5;
    vec2 corner = floor(at + 1e-3); // at the render size it is a pixel, not a bit less
    vec2 part = clamp(at - corner, 0.0, 1.0);
    vec4 found = textureGather(aoTexture, (corner + 1.0) / size, 0);
    vec4 depths = textureGather(aoTexture, (corner + 1.0) / size, 1);
    float depth = 1.0 / gl_FragCoord.w;
    vec4 difference = (depths - depth) / (0.03 * depth + 0.03);
    vec4 weights = vec4(1.0 - part.x, part.x, part.x, 1.0 - part.x) * vec4(part.y, part.y, 1.0 - part.y, 1.0 - part.y) *
                       exp(-difference * difference) + 1e-4;
    return dot(found, weights) / dot(weights, vec4(1.0));
}
// Screen-space reflections (see ssr.h): blends reflected screen radiance into environmentLight's specular reflection.
// Off (useScreenReflections 0) for transparent draws, decals, probe captures and when SSR is off.
#if !defined(DECAL) && !defined(NO_SSR)
uniform sampler2D ssrTexture;
uniform int useScreenReflections;
uniform vec2 ssrTexel; // 1 / the render size
#endif
#endif
// The depth prepass (RenderSystem) runs this same program with only what decides coverage: the vertex shader's
// position, then the mask and custom discards, and nothing else (plus normal and roughness when SSR is on)
uniform int depthOnly;
uniform int prepassWriteSurface;
uniform mat3 prepassViewNormal;

vec2 encodeOctNormal(vec3 n) {
    float l1 = abs(n.x) + abs(n.y) + abs(n.z);
    vec2 p = n.xy / max(l1, 1e-6);
    if (n.z < 0.0)
        p = (1.0 - abs(p.yx)) * vec2(p.x >= 0.0 ? 1.0 : -1.0, p.y >= 0.0 ? 1.0 : -1.0);
    return p;
}

vec3 toLinear(vec3 c) { return gammaCorrect == 1 ? pow(c, vec3(2.2)) : c; }

// Alpha-to-coverage (MSAA on): cut-out edges get a partial coverage instead of a hard discard. Set for the opaque
// draws of cut-out materials and of custom shaders that call cutBelow(); the alpha written below is then the coverage.
uniform int alphaToCoverage;
float cutCoverage = 1.0; // what cutBelow() leaves of the surface, for the alpha written at the end

#ifdef CUSTOM_SURFACE
// For custom shaders: cut the surface away where `value` is below `threshold`. A discard, or with MSAA a smooth
// edge (alpha-to-coverage, about one pixel wide).
void cutBelow(float value, float threshold) {
    float width = max(fwidth(value), 1e-5);
    if (alphaToCoverage == 1)
        cutCoverage = min(cutCoverage, clamp((value - threshold) / width + 0.5, 0.0, 1.0));
    else if (value < threshold)
        discard;
}

// A custom surface shader (see docs/materials.md, "Custom surface shaders"): its code goes in at the marker, and surface() is
// called once the base color and textures are known, before lighting. Colors are authored values, like the
// material's own: the engine converts them for lighting afterwards.
uniform float time; // seconds of game time
struct Surface {
    vec3 albedo;
    float alpha;
    vec3 emission;   // added to the material's own emission
    float metallic;  // 0 dielectric, 1 metal (the material's value and map)
    float roughness; // 0 mirror, 1 matte
    float occlusion; // 1 unoccluded; darkens the ambient light only
    float refraction; // 0..1 refraction strength for transparent surfaces (0: standard alpha blending)
    vec3 normal;     // world space, after the normal map
    vec2 uv;
    vec3 worldPos;
    vec3 viewDir;    // from the surface to the camera
};
//@CUSTOM_SURFACE_CODE
#endif

// The lightmap under this pixel, read once by main
int lightmapIndex = -1; // which lightmap, -1 for none
vec4 lightmapLight;     // rgb the light, a mask channel 0
vec4 lightmapDirection; // rgb the direction it comes from, a mask channel 1

void readLightmap()
{
#ifndef NO_BAKED
    if (LightmapCode < 0.0)
        return;
    int code = int(LightmapCode + 0.5);
    lightmapIndex = code / 4096;
    float layer = float(code - lightmapIndex * 4096);
    lightmapLight = textureLod(lightmaps, vec3(LightmapUv, layer), 0.0);
    lightmapDirection = textureLod(lightmaps, vec3(LightmapUv, layer + 1.0), 0.0);
    vec4 info = lightmapInfo[lightmapIndex];
    for (int k = 0; k < int(info.w); ++k) {
        float at = layer + info.z + float(k);
        // Which light it is cannot be blended between texels
        ivec2 size = textureSize(lightmaps, 0).xy;
        ivec2 texel = clamp(ivec2(LightmapUv * vec2(size)), ivec2(0), size - 1);
        int light = int(clamp(texelFetch(lightmaps, ivec3(texel, int(at)), 0).a, 0.0, 64.0) + 0.5);
        if (light <= 0)
            continue;
        light = min(light - 1 + int(info.y), 63);
        lightmapLight.rgb += textureLod(lightmaps, vec3(LightmapUv, at), 0.0).rgb * lightFlickers[light >> 2][light & 3];
    }
#endif
}

// How much of a light the static scene hides from here, as it was baked (0 when that is not known)
float bakedShadow(int mask)
{
    if (mask < 0 || mask / 4 != lightmapIndex)
        return 0.0;
    int channel = mask - (mask / 4) * 4;
    if (channel == 0) return 1.0 - lightmapLight.a;
    if (channel == 1) return 1.0 - lightmapDirection.a;
    float layer = float(int(LightmapCode + 0.5) - lightmapIndex * 4096 + 2);
    return 1.0 - textureLod(lightmaps, vec3(LightmapUv, layer), 0.0)[channel - 2];
}

// How much the sun's real-time shadow has to say here: 1 near the camera, 0 past its distance or without one
float sunShadowReach = 0.0;

const float SHADOW_CASCADE_BLEND = 0.2; // EngineConfig::SHADOW_CASCADE_BLEND

float cascadeShadow(int cascade, vec3 normal)
{
    // Normal offset of a couple of texels against acne; texels grow from cascade to cascade, so the offset does too
    vec3 offsetPos = FragPos + normal * cascadeTexels[cascade] * 1.5;
    vec3 projCoords = (cascadeMatrices[cascade] * vec4(offsetPos, 1.0)).xyz * 0.5 + 0.5;
    if (projCoords.z > 1.0) return 0.0;

    // 3x3 PCF: each tap is already a filtered 2x2 comparison. Taps outside the map read the border (lit).
    float lit = 0.0;
    vec2 texelSize = 1.0 / vec2(textureSize(shadowMap, 0).xy);
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 offset = vec2(float(x), float(y)) * texelSize * 1.5;
            lit += texture(shadowMap, vec4(projCoords.xy + offset, float(cascade), projCoords.z - 0.0005));
        }
    }
    return 1.0 - lit / 9.0;
}

float calculateShadow(vec3 normal)
{
    if (useShadows == 0) return 0.0;

    // The cascade that covers this distance; beyond the last there is no sun shadow
    float depth = dot(FragPos - viewPos, viewForward);
    int cascade = 0;
    while (cascade < cascadeCount && depth >= cascadeSplits[cascade])
        ++cascade;
    if (cascade >= cascadeCount) return 0.0;

    sunShadowReach = 1.0;
    float shadow = cascadeShadow(cascade, normal);
    if (cascade + 1 < cascadeCount) {
        // The end of each blends into the next one, which is blurrier, instead of changing in a line
        float from = mix(cascadeSplits[cascade], cascade > 0 ? cascadeSplits[cascade - 1] : 0.0, SHADOW_CASCADE_BLEND);
        float next = (depth - from) / (cascadeSplits[cascade] - from);
        return next > 0.0 ? mix(shadow, cascadeShadow(cascade + 1, normal), next) : shadow;
    }
    // Fades out over the last part of the shadow distance instead of ending in a line
    float end = cascadeSplits[cascade];
    sunShadowReach = 1.0 - smoothstep(end * 0.6, end, depth);
    return shadow * sunShadowReach;
}

// The depth the cube face facing `toFrag` stored for that point: a perspective depth along the major axis, with
// near 0.05 (RenderSystem's kPointShadowNear) and far = shadowFar
float cubeFaceDepth(vec3 toFrag, float far)
{
    const float near = 0.05;
    vec3 a = abs(toFrag);
    float z = max(a.x, max(a.y, a.z));
    float ndc = (far + near) / (far - near) - (2.0 * far * near) / ((far - near) * z);
    return ndc * 0.5 + 0.5;
}

float calculatePointShadow(Light light, vec3 normal)
{
    if (light.shadowSlot < 0) return bakedShadow(light.mask);
    vec3 toFrag = FragPos - light.position;
    float dist = length(toFrag);
    if (dist >= light.shadowFar) return bakedShadow(light.mask);

    // Normal offset of about two texels at this distance keeps lit surfaces from shadowing themselves (acne);
    // it grows with distance, as the texels do
    float texel = pointShadowTexel * dist;
    vec3 offsetPos = FragPos + normal * texel * 2.0;
    vec3 dir = offsetPos - light.position;

    // 5 taps across the face (each a filtered 2x2 comparison) soften the edge
    vec3 side = normalize(abs(dir.y) < 0.99 * length(dir) ? cross(dir, vec3(0.0, 1.0, 0.0)) : cross(dir, vec3(1.0, 0.0, 0.0)));
    vec3 up = normalize(cross(dir, side));
    vec3 taps[5] = vec3[](vec3(0.0), side, -side, up, -up);
    float lit = 0.0;
    for (int i = 0; i < 5; ++i) {
        vec3 tapDir = dir + taps[i] * texel * 1.5;
        lit += texture(pointShadowMaps, vec4(tapDir, float(light.shadowSlot)), cubeFaceDepth(tapDir, light.shadowFar));
    }
    return 1.0 - lit / 5.0;
}

// ---- PBR (Cook-Torrance: GGX distribution, Smith-GGX visibility, Schlick Fresnel) ----
const float PI = 3.14159265359;
const float MIN_ROUGHNESS = 0.045; // a perfectly smooth surface would have a highlight smaller than a pixel

float distributionGGX(float NdotH, float a2)
{
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Height-correlated Smith-GGX, already divided by 4 NdotL NdotV
float visibilitySmithGGX(float NdotL, float NdotV, float a2)
{
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// The scale and bias of the split-sum environment BRDF, as an analytic fit (Karis, "Physically Based Shading on
// Mobile"): the specular reflectance of F0 under a uniform environment is F0 * x + y
vec2 environmentBrdf(float roughness, float NdotV)
{
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

// Ambient light of one color, on a surface: the old diffuse term (albedo * ambient, none for a metal) and that color
// reflected by the surface's F0, so metals are not black. The scene's `ambient` goes through here; the sky's lighting is environmentLight.
vec3 ambientLight(vec3 ambientColor, vec3 albedo, float metallic, float roughness, vec3 F0, float NdotV, float occlusion)
{
    vec3 diffuse = albedo * (1.0 - metallic) * ambientColor;
    vec2 brdf = environmentBrdf(roughness, NdotV);
    vec3 specular = ambientColor * (F0 * brdf.x + brdf.y);
    return (diffuse + specular) * occlusion;
}

// The diffuse light a cubemap gives a surface facing n: its spherical harmonics (sphericalHarmonics.h), summed
vec3 probeIrradiance(int probe, vec3 n)
{
    int at = probe * 9;
    vec3 sum = probeSh[at] + probeSh[at + 1] * n.y + probeSh[at + 2] * n.z + probeSh[at + 3] * n.x +
               probeSh[at + 4] * (n.x * n.y) + probeSh[at + 5] * (n.y * n.z) +
               probeSh[at + 6] * (3.0 * n.z * n.z - 1.0) + probeSh[at + 7] * (n.x * n.z) +
               probeSh[at + 8] * (n.x * n.x - n.y * n.y);
    return max(sum, vec3(0.0));
}

// The light a surface facing N gets, from order 1 spherical harmonics (x the average, yzw its slope along y, z and x).
// Read as a plain slope they go below zero on the side away from a strong light, each color by a different amount, and
// what faces away comes out tinted; this curve has the same average and slope and never does (Geomerics)
float harmonicLight(vec4 c, vec3 N)
{
    float slope = length(c.yzw);
    if (c.x <= 1e-6 || slope <= 1e-6)
        return max(c.x, 0.0);
    float r = min(0.5 * slope / c.x, 1.0); // how directional: 0 from everywhere alike, 1 a single light
    float q = clamp(0.5 + 0.5 * dot(c.yzw / slope, N.yzx), 0.0, 1.0);
    float a = (1.0 - r) / (1.0 + r);
    float p = 1.0 + 2.0 * r;
    return c.x * (a + (1.0 - a) * (p + 1.0) * pow(q, p));
}

// The baked diffuse light around a point: rgb, and in a how much of the ambient it stands for (0 outside every volume)
vec4 bakedLight(vec3 N)
{
    vec3 sum = vec3(0.0);
    float left = 1.0;
    for (int i = 0; i < lightVolumeCount; ++i) {
        vec3 lo = lightVolumeMin[i].xyz, hi = lightVolumeMax[i].xyz;
        vec3 inside = min(FragPos - lo, hi - FragPos);
        float depth = min(inside.x, min(inside.y, inside.z));
        float blend = lightVolumeMin[i].w;
        float w = left * (blend > 1e-4 ? clamp(depth / blend, 0.0, 1.0) : step(0.0, depth));
        if (w <= 0.0)
            continue;
        vec3 last = lightVolumeGrid[i].xyz - 1.0;
        vec3 cell = (hi - lo) / last;
        // Off the surface a little, so a wall leans on the points in front of it rather than on those behind
        vec3 point = FragPos + N * 0.3 * min(cell.x, min(cell.y, cell.z));
        vec3 at = clamp((point - lo) / cell, vec3(0.0), last) + 0.5;
        vec3 light;
        for (int channel = 0; channel < 3; ++channel) {
            float layer = at.z + lightVolumeGrid[i].w + float(channel) * lightVolumeGrid[i].z;
            light[channel] = harmonicLight(textureLod(lightVolumes, vec3(at.xy, layer) * lightVolumeTexel, 0.0), N);
        }
        for (int k = 0; k < 4; ++k) {
            vec4 flicker = lightVolumeFlickers[i * 4 + k];
            if (flicker.w < 0.5)
                break;
            float layer = at.z + lightVolumeGrid[i].w + float(3 + k) * lightVolumeGrid[i].z;
            light += flicker.rgb * harmonicLight(textureLod(lightVolumes, vec3(at.xy, layer) * lightVolumeTexel, 0.0), N);
        }
        sum += light * lightVolumeMax[i].w * w;
        left -= w;
        if (left <= 0.001)
            break;
    }
    return vec4(sum, 1.0 - left);
}

#if defined(TRANSPARENT_SSR) && !defined(NO_SSR)
float ssrViewZ(float depth) {
    float denom = depth * 2.0 - 1.0 + ssrProjInfo.z;
    if (abs(denom) < 1e-6)
        denom = denom < 0.0 ? -1e-6 : 1e-6;
    return -ssrProjInfo.w / denom;
}

// Inline screen-space reflection trace for transparent surfaces (water, glass) against this frame's opaque depth
// and color copy, using Low quality's 16-step count plus 5 binary refinement steps.
vec4 traceTransparentSsr(vec3 worldPos, vec3 worldN, float roughness) {
    vec3 origin = (ssrView * vec4(worldPos, 1.0)).xyz;
    vec3 N = ssrViewNormal * worldN;
    float nLen = length(N);
    N = nLen > 1e-6 ? (N / nLen) : vec3(0.0, 0.0, 1.0);
    vec3 V = normalize(origin);
    vec3 R = normalize(reflect(V, N));
    float backFade = clamp(1.0 - max(R.z, 0.0) * 2.0, 0.0, 1.0);
    if (backFade <= 0.0)
        return vec4(0.0);

    vec3 startView = origin + N * (0.02 + 0.002 * abs(origin.z));
    float rayLength = ssrMaxDistance;
    if (startView.z + R.z * rayLength > -ssrNearPlane && R.z > 1e-5)
        rayLength = min(rayLength, max((-ssrNearPlane - startView.z) / R.z, 0.0));
    if (rayLength <= 1e-3)
        return vec4(0.0);

    vec3 endView = startView + R * rayLength;
    vec4 startClip = ssrProjection * vec4(startView, 1.0);
    vec4 endClip = ssrProjection * vec4(endView, 1.0);
    float k0 = 1.0 / max(startClip.w, 1e-5);
    float k1 = 1.0 / max(endClip.w, 1e-5);
    vec3 p0 = startClip.xyz * k0 * 0.5 + 0.5;
    vec3 p1 = endClip.xyz * k1 * 0.5 + 0.5;

    vec3 dp = p1 - p0;
    float tScreenMax = 1.0;
    if (abs(dp.x) > 1e-6)
        tScreenMax = min(tScreenMax, ((dp.x > 0.0 ? 1.0 : 0.0) - p0.x) / dp.x);
    if (abs(dp.y) > 1e-6)
        tScreenMax = min(tScreenMax, ((dp.y > 0.0 ? 1.0 : 0.0) - p0.y) / dp.y);
    tScreenMax = clamp(tScreenMax, 0.0, 1.0);
    if (tScreenMax <= 1e-5)
        return vec4(0.0);

    const int kSteps = 16;
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float dt = tScreenMax / float(kSteps);
    float t = dt * (0.25 + 0.75 * jitter);
    vec3 pStep = dp * dt;
    vec3 p = p0 + dp * t;
    float prevT = 0.0;
    bool hit = false;
    bool wasBehind = false;
    float hitT = 0.0;

    for (int i = 0; i < kSteps; ++i) {
        if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0)
            break;
        float sampledDepth = textureLod(opaqueDepthTexture, p.xy, 0.0).r;
        bool isBehind = sampledDepth < 1.0 && p.z > sampledDepth;
        if (isBehind && !wasBehind) {
            float lo = prevT;
            float hi = t;
            for (int b = 0; b < 5; ++b) {
                float mid = 0.5 * (lo + hi);
                vec3 mp = p0 + dp * mid;
                float mDepth = textureLod(opaqueDepthTexture, mp.xy, 0.0).r;
                if (mDepth < 1.0 && mp.z > mDepth)
                    hi = mid;
                else
                    lo = mid;
            }
            vec3 fp = p0 + dp * hi;
            float fDepth = textureLod(opaqueDepthTexture, fp.xy, 0.0).r;
            float fDiff = ssrViewZ(fDepth) - ssrViewZ(fp.z);
            if (fDepth < 1.0 && fDiff >= -0.02 && fDiff < ssrThickness) {
                hit = true;
                hitT = hi;
                break;
            }
        }
        wasBehind = isBehind;
        prevT = t;
        t += dt;
        p += pStep;
    }

    if (!hit)
        return vec4(0.0);

    vec3 hitP = p0 + dp * hitT;
    if (hitP.x < 0.0 || hitP.x > 1.0 || hitP.y < 0.0 || hitP.y > 1.0)
        return vec4(0.0);
    vec3 color = clamp(textureLod(opaqueColorTexture, hitP.xy, 0.0).rgb, vec3(0.0), vec3(64.0));
    if (any(isnan(color)) || any(isinf(color)))
        return vec4(0.0);

    float hitK = max(mix(k0, k1, hitT), 1e-6);
    vec3 hitView = mix(startView * k0, endView * k1, hitT) / hitK;
    vec2 edge = min(hitP.xy, 1.0 - hitP.xy);
    float edgeFade = smoothstep(0.0, 0.1, min(edge.x, edge.y));
    float travel = length(hitView - startView);
    float distFade = 1.0 - smoothstep(ssrMaxDistance * 0.75, ssrMaxDistance, travel);
    float roughFade = 1.0 - smoothstep(ssrMaxRoughness * 0.6, ssrMaxRoughness, roughness);
    float confidence = clamp(edgeFade * distFade * backFade * roughFade * ssrIntensity, 0.0, 1.0);
    return vec4(color, confidence);
}
#endif

// Image-based lighting: the diffuse light (irradiance as spherical harmonics) and the reflections (pre-filtered by
// roughness, split-sum with the BRDF table) of the sky and of the reflection probes around, blended: a probe's weight
// is how far inside its box the point is (0 at the edge, 1 from its blend distance in), and the sky fills what the
// weights leave of 1. Where there is a lightmap or baked light probes those give the diffuse light instead. Occlusion darkens both: the specular one with a cheaper, weaker term (Lagarde).
vec3 environmentLight(vec3 N, vec3 surfaceN, vec3 V, vec3 albedo, float metallic, float roughness, vec3 F0, float NdotV, float occlusion, out vec3 outSpecular)
{
    outSpecular = vec3(0.0);
    bool noSky = (iblMode == 0 && (skyBlend <= 0.0 || iblModeB == 0));
#if defined(TRANSPARENT_SSR) && !defined(NO_SSR)
    if (noSky && probeCount == 0 && lightVolumeCount == 0 && lightmapIndex < 0 && useTransparentSsr == 0)
        return vec3(0.0);
#elif !defined(DECAL) && !defined(NO_SSR)
    if (noSky && probeCount == 0 && lightVolumeCount == 0 && lightmapIndex < 0 && useScreenReflections == 0)
        return vec3(0.0);
#else
    if (noSky && probeCount == 0 && lightVolumeCount == 0 && lightmapIndex < 0)
        return vec3(0.0);
#endif
#ifdef ANALYTIC_BRDF
    vec2 brdf = environmentBrdf(roughness, NdotV);
#else
    vec2 brdf = textureLod(iblBrdf, vec2(NdotV, roughness), 0.0).rg;
#endif
    vec3 specularColor = F0 * brdf.x + brdf.y;
    // Rough surfaces reflect a direction nearer the normal than the mirror one
    vec3 R = reflect(-V, N);
    R = normalize(mix(N, R, (1.0 - roughness) * (sqrt(1.0 - roughness) + roughness)));
    float lod = roughness * iblMaxLod;

    vec4 weights = vec4(0.0);
    float total = 0.0;
    for (int i = 0; i < probeCount; ++i) {
        vec3 inside = min(FragPos - probeMin[i], probeMax[i] - FragPos);
        float depth = min(inside.x, min(inside.y, inside.z));
        float blend = probeInfo[i].x;
        weights[i] = blend > 1e-4 ? clamp(depth / blend, 0.0, 1.0) : (depth >= 0.0 ? 1.0 : 0.0);
        total += weights[i];
    }
    float scale = total > 1.0 ? 1.0 / total : 1.0;
    float skyWeight = 1.0 - min(total, 1.0);

    vec3 irradiance = vec3(0.0);
    vec3 reflected = vec3(0.0);
    if (!noSky && skyWeight > 0.0) {
        vec3 skyIrrA = vec3(0.0);
        vec3 skyRefA = vec3(0.0);
        if (iblMode != 0) {
            skyIrrA = iblColor;
            skyRefA = iblColor;
            if (iblMode == 2) {
                float c = cos(iblRotation), s = sin(iblRotation);
                vec3 rotatedN = vec3(c * N.x + s * N.z, N.y, -s * N.x + c * N.z);
                vec3 rotatedR = vec3(c * R.x + s * R.z, R.y, -s * R.x + c * R.z);
                if (lightmapIndex < 0) // the lightmap has the sky's diffuse light
                    skyIrrA = textureLod(probeCubes, vec4(rotatedN, 0.0), 2.0).rgb * iblColor;
                skyRefA = textureLod(probeCubes, vec4(rotatedR, 1.0), lod).rgb * iblColor;
            }
        }
        vec3 skyIrradiance = skyIrrA;
        vec3 skyReflected = skyRefA;
        if (skyBlend > 0.0) {
            vec3 skyIrrB = vec3(0.0);
            vec3 skyRefB = vec3(0.0);
            if (iblModeB != 0) {
                skyIrrB = iblColorB;
                skyRefB = iblColorB;
                if (iblModeB == 2) {
                    float cB = cos(iblRotationB), sB = sin(iblRotationB);
                    vec3 rotatedNB = vec3(cB * N.x + sB * N.z, N.y, -sB * N.x + cB * N.z);
                    vec3 rotatedRB = vec3(cB * R.x + sB * R.z, R.y, -sB * R.x + cB * R.z);
                    if (lightmapIndex < 0)
                        skyIrrB = textureLod(probeCubes, vec4(rotatedNB, 2.0), 2.0).rgb * iblColorB;
                    skyRefB = textureLod(probeCubes, vec4(rotatedRB, 3.0), lod).rgb * iblColorB;
                }
            }
            skyIrradiance = mix(skyIrrA, skyIrrB, skyBlend);
            skyReflected = mix(skyRefA, skyRefB, skyBlend);
        }
        irradiance += skyIrradiance * skyWeight;
        reflected += skyReflected * skyWeight;
    }
    if (probeCount > 0) {
        for (int i = 0; i < probeCount; ++i) {
            float w = weights[i] * scale * probeInfo[i].y;
            if (w <= 0.0)
                continue;
            if (lightmapIndex < 0)
                irradiance += probeIrradiance(i, N) * w;
            vec3 dir = R;
            if (probeInfo[i].w > 0.5) {
                // Where the reflection ray leaves the box, seen from the probe's center: a wall appears where it is
                vec3 safeR = mix(R, vec3(1e-5), lessThan(abs(R), vec3(1e-5)));
                vec3 toMax = (probeMax[i] - FragPos) / safeR;
                vec3 toMin = (probeMin[i] - FragPos) / safeR;
                vec3 far = max(toMax, toMin);
                float t = max(min(far.x, min(far.y, far.z)), 0.0);
                dir = FragPos + R * t - probeCenter[i];
            }
            reflected += textureLod(probeCubes, vec4(dir, probeInfo[i].z), lod).rgb * w;
        }
    }
    if (lightmapIndex >= 0) {
        // Baked for the surface as it is; the normal map's bumps turn toward or away from where the light comes from
        float bumps = max(1.0 + dot(lightmapDirection.rgb, N), 0.0) / max(1.0 + dot(lightmapDirection.rgb, surfaceN), 0.05);
        irradiance = lightmapLight.rgb * lightmapInfo[lightmapIndex].x * bumps;
    } else if (lightVolumeCount > 0) {
        vec4 baked = bakedLight(N);
        irradiance = irradiance * (1.0 - baked.a) + baked.rgb;
    }
    vec3 diffuse = irradiance * albedo * (1.0 - metallic) * (vec3(1.0) - specularColor);
#if defined(TRANSPARENT_SSR) && !defined(NO_SSR)
    if (useTransparentSsr == 1 && roughness < ssrMaxRoughness && ssrMaxRoughness > 1e-4 && ssrIntensity > 0.0) {
        vec4 tSsr = traceTransparentSsr(FragPos, N, roughness);
        reflected = mix(reflected, tSsr.rgb, tSsr.a);
    }
#elif !defined(DECAL) && !defined(NO_SSR)
    if (useScreenReflections == 1) {
        vec4 ssr = texture(ssrTexture, gl_FragCoord.xy * ssrTexel);
        reflected = mix(reflected, ssr.rgb, ssr.a);
    }
#endif
    float specularOcclusion = clamp(pow(NdotV + occlusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion, 0.0, 1.0);
    outSpecular = reflected * specularColor * specularOcclusion;
    return diffuse * occlusion + outSpecular;
}

// The 4 bytes (a uint) of the index list that hold entry `e`; the block is picked by constant-indexed branches
uint indexWord(int e)
{
    int word = e >> 2;
    int block = word / CLUSTER_INDEX_BLOCK_UINTS;
    int local = word - block * CLUSTER_INDEX_BLOCK_UINTS;
    int slot = local >> 2, lane = local & 3;
    if (block == 0) return clusterIndices0[slot][lane];
#if CLUSTER_INDEX_BLOCKS > 1
    if (block == 1) return clusterIndices1[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 2
    if (block == 2) return clusterIndices2[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 3
    if (block == 3) return clusterIndices3[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 4
    if (block == 4) return clusterIndices4[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 5
    if (block == 5) return clusterIndices5[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 6
    if (block == 6) return clusterIndices6[slot][lane];
#endif
#if CLUSTER_INDEX_BLOCKS > 7
    if (block == 7) return clusterIndices7[slot][lane];
#endif
    return 0u;
}

Light makeLight(vec4 v0, vec4 v1, vec4 v2, vec4 v3, vec4 v4)
{
    Light light;
    light.position = v0.xyz;
    light.range = v0.w;
    light.color = v1.xyz;
    light.intensity = v1.w;
    light.direction = v2.xyz;
    light.mask = int(floor(v3.x + 0.5));
    light.type = int(v3.w + 0.5);
    light.cutOff = v4.x;
    light.outerCutOff = v4.y;
    light.shadowFar = v4.z;
    light.shadowSlot = int(floor(v4.w + 0.5));
    return light;
}

// What one light adds to a surface: its PBR direct light, shadowed, attenuated (point and spot lights:
// window / (1 + (d / (range / 25))^2) with the window (1 - (d / range)^4)^2 that is exactly 0 at the range, see
// lightAttenuation in clusteredLights.h) and cut by the spot cone. `shadowedSun`: the directional
// light the sun's cascades are of. Shadows, the costly part, are only looked up for a light that reaches the surface.
vec3 shadeLight(Light light, vec3 normal, vec3 surfaceNormal, vec3 viewDir, vec3 albedo, float metallic, float roughness,
                vec3 F0, float NdotV, float a2, float occlusion, bool shadowedSun)
{
    float attenuation = 1.0;
    vec3 lightDir;
    if (light.type == 0) {
        lightDir = normalize(-light.direction);
    } else {
        vec3 toLight = light.position - FragPos;
        float dist = length(toLight);
        if (dist >= light.range)
            return vec3(0.0);
        lightDir = toLight / max(dist, 1e-6);
        float ratio = dist / light.range;
        float ratio2 = ratio * ratio;
        float window = 1.0 - ratio2 * ratio2;
        float core = dist * 25.0 / light.range; // dist / (range * EngineConfig::LIGHT_CORE_FRACTION)
        attenuation = window * window / (1.0 + core * core);
    }

    light.color = toLinear(light.color);
    // The light's color * intensity is the radiance times PI: the Lambert term albedo / PI then gives
    // albedo * color * intensity * NdotL, the brightness the Blinn-Phong shading had, so scenes keep their exposure
    vec3 radiance = light.color * light.intensity * PI;
    float NdotL = max(dot(normal, lightDir), 0.0);
    if (NdotL <= 0.0)
        return vec3(0.0); // faces away: no shadow to look up either
    vec3 halfDir = normalize(lightDir + viewDir);
    float NdotH = max(dot(normal, halfDir), 0.0);
    vec3 F = fresnelSchlick(max(dot(halfDir, viewDir), 0.0), F0);
    vec3 specular = distributionGGX(NdotH, a2) * visibilitySmithGGX(NdotL, NdotV, a2) * F;
    vec3 diffuse = (vec3(1.0) - F) * (1.0 - metallic) * albedo / PI;
    vec3 direct = (diffuse + specular) * radiance * NdotL;

    float spotFactor = 1.0;
    if (light.type == 2) {
        float theta = dot(lightDir, normalize(-light.direction));
        float epsilon = max(light.cutOff - light.outerCutOff, 1e-5);
        spotFactor = clamp((theta - light.outerCutOff) / epsilon, 0.0, 1.0);
    }

    float shadowFactor;
    if (light.type != 0) {
        if (spotFactor <= 0.0)
            return vec3(0.0);
        shadowFactor = calculatePointShadow(light, surfaceNormal);
    } else if (shadowedSun) {
        float shadow = calculateShadow(surfaceNormal); // sets sunShadowReach
        shadowFactor = max(shadow, bakedShadow(light.mask) * (1.0 - sunShadowReach));
    } else {
        shadowFactor = bakedShadow(light.mask); // another directional light has only what was baked
    }

    return ((1.0 - shadowFactor) * direct) * (attenuation * spotFactor);
}

#ifdef IMPOSTOR
const float IMPOSTOR_VIEWS = 8.0;     // Impostors::kViews
const float IMPOSTOR_PADDING = 0.0625; // kPadding / kCell

// The model's surface along the pixel's ray, from the three pictures: sets FragPos and Normal (in the world)
void readImpostor(out vec4 color, out vec3 emitted)
{
    vec3 ray = normalize(ImpostorRay);
    color = vec4(0.0);
    emitted = vec3(0.0);
    vec3 normalSum = vec3(0.0);
    float distanceSum = 0.0;
    for (int i = 0; i < 3; ++i) {
        if (ImpostorWeights[i] <= 0.0)
            continue;
        vec3 axis = ImpostorViews[i].xyz;
        vec2 cell = vec2(mod(ImpostorViews[i].w + 0.5, IMPOSTOR_VIEWS) - 0.5, floor((ImpostorViews[i].w + 0.5) / IMPOSTOR_VIEWS));
        cell.x = floor(cell.x + 0.5);
        vec3 side = normalize(vec3(axis.z, 0.0, -axis.x));
        vec3 up = cross(axis, side);
        vec3 reach = vec3(dot(impostorExtent, abs(side)), dot(impostorExtent, abs(up)), dot(impostorExtent, abs(axis)));
        float start = dot(ImpostorEye, axis);
        float along = min(dot(ray, axis), -0.05);

        // Where the ray meets the plane through the model's middle, then, with the depth found there, the surface. From
        // the blurred pictures to the sharp ones, so a part away from the middle is found from the empty space the
        // ray first meets.
        vec3 point = ImpostorEye + ray * (-start / along);
        vec2 at = vec2(dot(point, side), dot(point, up)) / reach.xy;
        vec2 scale = vec2((0.5 - IMPOSTOR_PADDING) / IMPOSTOR_VIEWS);
        vec2 middle = (cell + 0.5) / IMPOSTOR_VIEWS;
        vec2 dx = dFdx(at) * scale, dy = dFdy(at) * scale;
        float travel = -start / along;
        // One look is enough for a model a few pixels across, and for the depth prepass
        bool small = max(length(dx), length(dy)) * IMPOSTOR_VIEWS > 0.03;
        for (int blur = small || depthOnly == 1 ? 1 : 3; blur >= 0; blur -= 2) {
            vec2 uv = middle + clamp(at, vec2(-1.1), vec2(1.1)) * scale;
            float coverage = textureLod(material.diffuse, uv, float(blur)).a;
            float depth = textureLod(material.normal, uv, float(blur)).a;
            if (coverage < 0.02)
                continue;
            travel = ((depth / coverage * 2.0 - 1.0) * reach.z - start) / along;
            point = ImpostorEye + ray * travel;
            at = vec2(dot(point, side), dot(point, up)) / reach.xy;
        }
        vec2 uv = middle + clamp(at, vec2(-1.1), vec2(1.1)) * scale;
        vec4 texel = textureGrad(material.diffuse, uv, dx, dy);
        color += texel * ImpostorWeights[i];
        normalSum += (textureGrad(material.normal, uv, dx, dy).rgb * 2.0 - texel.a) * ImpostorWeights[i];
        emitted += textureGrad(material.emission, uv, dx, dy).rgb * ImpostorWeights[i];
        distanceSum += travel * texel.a * ImpostorWeights[i];
    }
    float coverage = max(color.a, 1e-3);
    color.rgb /= coverage;
    emitted /= coverage;
    FragPos = vec3(ImpostorModel * vec4(impostorCenter + ImpostorEye + ray * (distanceSum / coverage), 1.0));
    Normal = ImpostorNormal * (length(normalSum) > 1e-4 ? normalSum : vec3(0.0, 1.0, 0.0));
}
#endif

#ifdef TERRAIN
uniform sampler2D terrainHeights;
uniform sampler2D terrainWeights;
uniform sampler2DArray terrainColors;
uniform sampler2DArray terrainNormals;
uniform vec4 terrainPlace;
uniform vec3 terrainShape;
uniform vec4 terrainLayers[4]; // color, roughness
uniform vec4 terrainTiles;     // how many times each repeats in a world unit

float terrainNoise(vec2 p) {
    vec2 cell = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 corners = fract(sin(vec4(dot(cell, vec2(127.1, 311.7)), dot(cell + vec2(1.0, 0.0), vec2(127.1, 311.7)),
                                  dot(cell + vec2(0.0, 1.0), vec2(127.1, 311.7)), dot(cell + 1.0, vec2(127.1, 311.7)))) * 43758.5453);
    return mix(mix(corners.x, corners.y, f.x), mix(corners.z, corners.w, f.x), f.y);
}

// The ground's normal, from the heights around; farther apart the farther away, so that it does not sparkle
vec3 terrainNormal() {
    float lod = max(textureQueryLod(terrainHeights, TexCoords).y, 0.0);
    float apart = exp2(lod);
    float left, right, back, front;
    if (lod <= 0.0) {
        // Up close, between the samples to the bit: what the GPU's own reading rounds to would show as rings
        vec2 place = TexCoords * terrainShape.y - 0.5;
        vec2 part = fract(place);
        ivec2 at = ivec2(floor(place)), last = ivec2(terrainShape.y) - 1;
        float h[16];
        for (int i = 0; i < 16; ++i)
            h[i] = texelFetch(terrainHeights, clamp(at + ivec2(i & 3, i >> 2) - 1, ivec2(0), last), 0).r;
        left = mix(mix(h[4], h[5], part.x), mix(h[8], h[9], part.x), part.y);
        right = mix(mix(h[6], h[7], part.x), mix(h[10], h[11], part.x), part.y);
        back = mix(mix(h[1], h[2], part.x), mix(h[5], h[6], part.x), part.y);
        front = mix(mix(h[9], h[10], part.x), mix(h[13], h[14], part.x), part.y);
    } else {
        vec2 off = vec2(apart / terrainShape.y, 0.0);
        left = textureLod(terrainHeights, TexCoords - off.xy, lod).r;
        right = textureLod(terrainHeights, TexCoords + off.xy, lod).r;
        back = textureLod(terrainHeights, TexCoords - off.yx, lod).r;
        front = textureLod(terrainHeights, TexCoords + off.yx, lod).r;
    }
    float run = 2.0 * apart * terrainPlace.w;
    return normalize(vec3((left - right) * terrainShape.x, run, (back - front) * terrainShape.x));
}

// The paint: the layers there, by how much of each there is. The normal, in and out, is the ground's.
void readTerrain(inout vec3 normal, out vec3 color, out float roughness) {
    vec4 weights = texture(terrainWeights, TexCoords);
    weights /= max(weights.x + weights.y + weights.z + weights.w, 1e-3);
    color = vec3(0.0);
    roughness = 0.0;
    vec2 bumps = vec2(0.0);
    for (int i = 0; i < 4; ++i) {
        vec3 place = vec3(FragPos.xz * terrainTiles[i] * vec2(1.0, -1.0), float(i));
        vec3 texel = texture(terrainColors, place, textureBias).rgb;
        vec2 bump = texture(terrainNormals, place, textureBias).rg * 2.0 - 1.0;
        color += weights[i] * texel * terrainLayers[i].rgb;
        bumps += weights[i] * bump;
        roughness += weights[i] * terrainLayers[i].a;
    }
    // Uneven, so that large ground is not flat paint, and what repeats shows less
    color *= 0.86 + 0.16 * terrainNoise(FragPos.xz * 0.9) + 0.12 * terrainNoise(FragPos.xz * 0.07);
    normal = normalize(normal + vec3(bumps.x, 0.0, -bumps.y));
}
#endif

#ifdef VOLUMETRIC_FOG
uniform sampler2D sceneDepth; // twice the size of this picture
uniform vec4 projInfo;        // see ssao.frag
uniform mat3 viewToWorld;
uniform vec3 airColor;
uniform vec3 airAmbient;  // the light from everywhere
uniform vec4 airShape;    // density, the height it starts to thin above, how fast, how far it is drawn
uniform float airForward; // how much of the light goes on the way it was going
uniform int airSteps;
uniform int airFrame;

// How much light that comes from one direction is turned to another (Henyey-Greenstein; 1 for evenly to all)
float turned(float cosine)
{
    float g = airForward;
    return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * cosine, 1e-4), 1.5);
}

float sunReaches(float depth)
{
    if (useShadows == 0) return 1.0;
    for (int i = 0; i < cascadeCount; ++i) {
        if (depth < cascadeSplits[i]) {
            vec3 at = (cascadeMatrices[i] * vec4(FragPos, 1.0)).xyz * 0.5 + 0.5;
            return at.z > 1.0 ? 1.0 : texture(shadowMap, vec4(at.xy, float(i), at.z - 0.0005));
        }
    }
    return 1.0;
}

// What a directional light gives the air along the ray, where nothing is in its way
vec3 sunLight(int i, vec3 ray)
{
    Light sun = makeLight(directionalData[i * 5], directionalData[i * 5 + 1], directionalData[i * 5 + 2],
                          directionalData[i * 5 + 3], directionalData[i * 5 + 4]);
    return toLinear(sun.color) * sun.intensity * 0.25 * turned(dot(ray, normalize(-sun.direction)));
}

// The light of the lamps that reaches FragPos and turns toward the camera, which looks along `ray`
vec3 lampLight(vec3 ray, float depth)
{
    vec3 light = vec3(0.0);
    ivec2 tile = min(ivec2(gl_FragCoord.xy * 2.0 * clusterTileScale), ivec2(CLUSTER_GRID_X - 1, CLUSTER_GRID_Y - 1));
    int slice = clamp(int(floor(log2(max(depth, 1e-3)) * clusterZ.x + clusterZ.y)), 0, CLUSTER_GRID_Z - 1);
    int cluster = (slice * CLUSTER_GRID_Y + tile.y) * CLUSTER_GRID_X + tile.x;
    uint entry = clusterGrid[cluster >> 2][cluster & 3];
    int listStart = int(entry >> 9u), count = int(entry & 511u);
    for (int k = 0; k < count; ++k) {
        uint word = indexWord(listStart + k);
        int base = int((word >> uint(((listStart + k) & 3) * 8)) & 255u) * 5;
        Light lamp = makeLight(lightData[base], lightData[base + 1], lightData[base + 2], lightData[base + 3],
                               lightData[base + 4]);
        vec3 toLight = lamp.position - FragPos;
        float dist = length(toLight);
        if (dist >= lamp.range)
            continue;
        vec3 direction = toLight / max(dist, 1e-4);
        // As shadeLight does
        float ratio = dist / lamp.range;
        float window = 1.0 - ratio * ratio * ratio * ratio;
        float core = dist * 25.0 / lamp.range;
        float amount = window * window / (1.0 + core * core);
        if (lamp.type == 2)
            amount *= clamp((dot(direction, normalize(-lamp.direction)) - lamp.outerCutOff) /
                                max(lamp.cutOff - lamp.outerCutOff, 1e-5), 0.0, 1.0);
        if (amount <= 0.0)
            continue;
        if (lamp.shadowSlot >= 0 && dist < lamp.shadowFar)
            amount *= texture(pointShadowMaps, vec4(-toLight, float(lamp.shadowSlot)),
                              cubeFaceDepth(-toLight, lamp.shadowFar));
        light += toLinear(lamp.color) * lamp.intensity * 0.25 * amount * turned(dot(ray, direction));
    }
    return light;
}

void main()
{
    ivec2 depthSize = textureSize(sceneDepth, 0);
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * 2, depthSize - 1);
    float stored = texelFetch(sceneDepth, pixel, 0).r;
    float depth = projInfo.w / (stored * 2.0 - 1.0 + projInfo.z);
    FogDepth = depth;

    vec2 ndc = (vec2(pixel) + 0.5) / vec2(depthSize) * 2.0 - 1.0;
    vec3 along = vec3(ndc * projInfo.xy, -1.0); // one unit of depth of the ray
    float perDepth = length(along);
    vec3 ray = viewToWorld * along / perDepth;
    float end = stored >= 1.0 ? airShape.w : min(depth * perDepth, airShape.w);

    // Where in its step each pixel looks: a 4x4 pattern, which the blur averages out
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    const float bayer[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    float start = fract((bayer[cell.y * 4 + cell.x] + 0.5) / 16.0 + float(airFrame) * 0.61803399);

    // The first directional light has shadows; the others reach everywhere, as the ambient does
    vec3 everywhere = airAmbient, sun = directionalCount > 0 ? sunLight(0, ray) : vec3(0.0);
    for (int i = 1; i < directionalCount; ++i)
        everywhere += sunLight(i, ray);

    vec3 light = vec3(0.0);
    float left = 1.0, to = 0.0;
    for (int i = 0; i < airSteps; ++i) {
        // Short steps near the camera, longer ones away
        float from = to, part = float(i + 1) / float(airSteps);
        to = part * sqrt(part) * end;
        float at = mix(from, to, start);
        FragPos = viewPos + ray * at;
        float density = airShape.x * exp(-airShape.z * max(FragPos.y - airShape.y, 0.0));
        if (density < 1e-6)
            continue;
        // What is lit along the step and gets through the rest of it
        float through = exp(-density * (to - from));
        vec3 here = everywhere + lampLight(ray, at / perDepth);
        if (directionalCount > 0)
            here += sun * sunReaches(at / perDepth);
        light += left * (1.0 - through) * airColor * here;
        left *= through;
        if (left < 0.005)
            break;
    }
    FragColor = vec4(light, left);
}
#else
#ifdef PARALLAX
// Steps down the view ray through the height field until it goes under it, then places the hit between the last two
// steps. The frame comes from the screen derivatives of the position and the texture coordinates, so it follows the
// texture's own directions whatever tangents the mesh has (or none). More steps when looking along the surface.
vec2 parallaxUv(vec2 uv, vec3 normal, vec3 toEye) {
    vec2 uvX = dFdx(uv), uvY = dFdy(uv);
    vec3 posX = dFdx(FragPos), posY = dFdy(FragPos);
    vec3 acrossY = cross(posY, normal), acrossX = cross(normal, posX);
    vec3 alongU = acrossY * uvX.x + acrossX * uvY.x;
    vec3 alongV = acrossY * uvX.y + acrossX * uvY.y;
    float longest = max(dot(alongU, alongU), dot(alongV, alongV));
    if (longest <= 0.0)
        return uv;
    // Flipped when the picture is (a capture drawn upside down turns the screen's axes around the normal)
    float turned = dot(posX, acrossY) < 0.0 ? -1.0 : 1.0;
    alongU *= turned * inversesqrt(longest);
    alongV *= turned * inversesqrt(longest);
    vec3 eye = normalize(toEye);
    vec3 eyeTs = vec3(dot(eye, alongU), dot(eye, alongV), dot(eye, normal));
    if (eyeTs.z <= 0.0)
        return uv;
    float steps = floor(mix(32.0, 8.0, eyeTs.z));
    float layer = 1.0 / steps;
    // Past this grazing angle the shift stops growing: the surface would smear across the screen
    vec2 shift = eyeTs.xy / max(eyeTs.z, 0.2) * heightScale * layer;
    vec2 at = uv;
    float depth = 0.0;
    float below = 1.0 - textureGrad(heightMap, at, uvX, uvY).r;
    for (int i = 0; i < 32 && depth < below; ++i) {
        at -= shift;
        depth += layer;
        below = 1.0 - textureGrad(heightMap, at, uvX, uvY).r;
    }
    // Between the step that went under and the one before it, where the ray crosses the height field
    vec2 before = at + shift;
    float under = below - depth;
    float over = (1.0 - textureGrad(heightMap, before, uvX, uvY).r) - (depth - layer);
    float weight = under - over != 0.0 ? under / (under - over) : 0.0;
    return mix(at, before, clamp(weight, 0.0, 1.0));
}
#endif

void main()
{
#ifndef IMPOSTOR
    // The texture coordinates the material is read at: moved by the height map, when there is one (an impostor has
    // none: it reads its pictures)
    vec2 uv = TexCoords;
#endif
#ifdef IMPOSTOR
    vec4 impostorColor;
    vec3 impostorEmission;
    readImpostor(impostorColor, impostorEmission);
#endif
#ifdef TERRAIN
    vec3 normal = terrainNormal();
#else
    vec3 normal = normalize(Normal);
#endif
    // Back faces of double-sided materials are lit as the front
    if (doubleSided == 1 && !gl_FrontFacing)
        normal = -normal;
    // Shadow lookups offset along the surface itself: the normal map's bumps would make them miss
    vec3 surfaceNormal = normal;
#ifdef PARALLAX
    if (heightScale > 0.0)
        uv = parallaxUv(TexCoords, normal, viewPos - FragPos);
#endif

#if !defined(IMPOSTOR) && !defined(TERRAIN)
    // Sampled unconditionally, like the other textures; without a normal map the result is not used
    vec2 normalTexel = texture(material.normal, uv, textureBias).rg * 2.0 - 1.0;
    if (useNormalMap == 1 && dot(Tangent.xyz, Tangent.xyz) > 0.0) {
        // Tangent frame: the tangent made perpendicular to the interpolated normal, the bitangent from their cross
        vec3 tangent = normalize(Tangent.xyz - normal * dot(normal, Tangent.xyz));
        vec3 bitangent = cross(normal, tangent) * Tangent.w;
        vec3 mapped = vec3(normalTexel, sqrt(max(1.0 - dot(normalTexel, normalTexel), 0.0)));
        normal = normalize(mat3(tangent, bitangent, normal) * mapped);
    }
#endif

    vec3 viewDir = normalize(viewPos - FragPos);

#ifdef IMPOSTOR
    float metallic = material.metallic;
    float roughness = material.roughness;
    float materialOcclusion = material.occlusionStrength;
    vec4 diffuseSample = impostorColor;
#elif defined(TERRAIN)
    float metallic = 0.0;
    float roughness;
    float materialOcclusion = 1.0;
    vec4 diffuseSample = vec4(1.0);
    readTerrain(normal, diffuseSample.rgb, roughness);
#else
    // Sampled unconditionally: texture lookups in a branch get unreliable derivatives at triangle edges
    vec4 diffuseTexel = texture(material.diffuse, uv, textureBias);
    vec3 metallicRoughnessTexel = texture(material.metallicRoughness, uv, textureBias).rgb;
    float metallic = clamp(material.metallic * metallicRoughnessTexel.b, 0.0, 1.0);
    float roughness = clamp(material.roughness * metallicRoughnessTexel.g, 0.0, 1.0);
    float materialOcclusion = 1.0 + material.occlusionStrength * (texture(material.occlusionMap, uv, textureBias).r - 1.0);
    vec4 diffuseSample = useSolidDiffuseColor == 1 ? vec4(solidDiffuseColor, 1.0)
                                                   : diffuseTexel * vec4(baseColorFactor.rgb, 1.0);
    diffuseSample.a *= baseColorFactor.a;
#endif
#ifdef DECAL
    // Gone by the top and the bottom of its box, so where it goes over an edge it does not end in a line
    diffuseSample *= vec4(DecalColor.rgb, DecalColor.a * clamp((0.5 - abs(DecalHeight)) * 6.0, 0.0, 1.0));
    // Where it is clear there is nothing to light. Not a discard: with one, and more than one return, Apple's compiler
    // makes the lit color come out 0.
    if (decalMultiply == 1 || diffuseSample.a < 0.004) {
        float seen = diffuseSample.a;
        if (fogMode != 0) {
            float away = length(viewPos - FragPos);
            seen *= fogMode == 1 ? 1.0 - clamp((away - fogStart) / (fogFinish - fogStart), 0.0, 1.0)
                                 : exp(-away * away * fogDensity * fogDensity);
        }
        FragColor = decalMultiply == 1 ? vec4(mix(vec3(1.0), toLinear(diffuseSample.rgb), seen), 1.0) : vec4(0.0);
        return;
    }
#endif
    float refraction = clamp(materialRefraction, 0.0, 1.0);
#ifdef CUSTOM_SURFACE
    Surface surf;
    surf.albedo = diffuseSample.rgb;
    surf.alpha = diffuseSample.a;
    surf.emission = vec3(0.0);
    surf.metallic = metallic;
    surf.roughness = roughness;
    surf.occlusion = materialOcclusion;
    surf.refraction = refraction;
    surf.normal = normal;
    surf.uv = uv;
    surf.worldPos = FragPos;
    surf.viewDir = viewDir;
#ifdef CUSTOM_HAS_SURFACE
    surface(surf);
#endif
    diffuseSample = vec4(surf.albedo, surf.alpha);
    normal = normalize(surf.normal);
    metallic = clamp(surf.metallic, 0.0, 1.0);
    roughness = clamp(surf.roughness, 0.0, 1.0);
    materialOcclusion = clamp(surf.occlusion, 0.0, 1.0);
    refraction = clamp(surf.refraction, 0.0, 1.0);
#endif
#ifdef ALPHA_MASK
    // Only in the mask variant: any discard in a shader turns off hidden surface removal on tile-based GPUs,
    // which slows down every opaque draw that uses it
    if (alphaToCoverage == 1)
        cutCoverage = min(cutCoverage, clamp((diffuseSample.a - alphaCutoff) / max(fwidth(diffuseSample.a), 1e-4) + 0.5, 0.0, 1.0));
    else if (diffuseSample.a < alphaCutoff)
        discard;
    if (cutCoverage <= 0.0)
        discard; // covers no sample: not worth lighting
#endif
#ifndef DECAL
    if (depthOnly == 1) {
        FragColor = vec4(0.0, 0.0, 0.0, cutCoverage); // of the samples, with alpha-to-coverage
#ifndef IMPOSTOR_CAPTURE
        vec4 prepassOut = vec4(0.0);
        if (prepassWriteSurface == 1) {
            vec3 viewN = prepassViewNormal * normal;
            float len = length(viewN);
            viewN = len > 1e-6 ? (viewN / len) : vec3(0.0, 0.0, 1.0);
            prepassOut = vec4(encodeOctNormal(viewN), roughness, unlit == 1 ? 0.0 : 1.0);
        }
        PrepassSurface = prepassOut;
#endif
    } else
#endif
    {
#ifdef IMPOSTOR_CAPTURE
    FragColor = vec4(diffuseSample.rgb, 1.0);
    CaptureSurface = vec4(normal * 0.5 + 0.5, dot(captureDepth, vec4(FragPos, 1.0)));
    CaptureMaterial = vec4(roughness, metallic, materialOcclusion, 1.0);
    CaptureEmission = vec4(toLinear(material.emissionColor) * toLinear(texture(material.emission, TexCoords).rgb) *
                               material.emissionStrength * captureEmission, 1.0);
#else
    // SSAO and the material's occlusion map darken the ambient light only
#ifdef TRANSPARENT_SSR
    float occlusion = materialOcclusion;
#else
    float occlusion = ambientOcclusion() * materialOcclusion;
#endif
    vec3 albedo = toLinear(diffuseSample.rgb);
#ifdef IMPOSTOR
    vec3 emissionResult = impostorEmission * material.emissionStrength;
#elif defined(TERRAIN)
    vec3 emissionResult = vec3(0.0);
#else
    vec3 emissionTex = texture(material.emission, uv, textureBias).rgb;
    vec3 emissionResult = toLinear(material.emissionColor) * material.emissionStrength * toLinear(emissionTex);
#endif
#ifdef CUSTOM_SURFACE
    emissionResult += toLinear(surf.emission);
#endif

    readLightmap();

    vec3 result = emissionResult;

    // F0: what a dielectric reflects head-on (4%) and a metal reflects of its base color
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    roughness = max(roughness, MIN_ROUGHNESS);
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotV = max(dot(normal, viewDir), 1e-4);

    int clusterLights = 0; // the lights of this pixel's cluster, for the heat map
    if (unlit == 1) {
        result += albedo;
    } else if (numLights == 0) {
        result += ambientLight(vec3(0.7), albedo, metallic, roughness, F0, NdotV, occlusion);
    } else {
        vec3 unlitStart = result;
        result += ambientLight(sceneAmbient, albedo, metallic, roughness, F0, NdotV, occlusion);
        // Directional lights: always applied
        for (int i = 0; i < directionalCount; ++i) {
            Light light = makeLight(directionalData[i * 5], directionalData[i * 5 + 1], directionalData[i * 5 + 2],
                                    directionalData[i * 5 + 3], directionalData[i * 5 + 4]);
            result += shadeLight(light, normal, surfaceNormal, viewDir, albedo, metallic, roughness, F0, NdotV, a2,
                                 occlusion, i == 0); // the first one is the shadowed sun
        }
        // Point and spot lights: the ones of this pixel's cluster (screen tile, depth slice from 1 / gl_FragCoord.w)
        ivec2 tile = min(ivec2(gl_FragCoord.xy * clusterTileScale), ivec2(CLUSTER_GRID_X - 1, CLUSTER_GRID_Y - 1));
        int slice = clamp(int(floor(-log2(gl_FragCoord.w) * clusterZ.x + clusterZ.y)), 0, CLUSTER_GRID_Z - 1);
        int cluster = (slice * CLUSTER_GRID_Y + tile.y) * CLUSTER_GRID_X + tile.x;
        uint entry = clusterGrid[cluster >> 2][cluster & 3];
        int listStart = int(entry >> 9u);
        clusterLights = int(entry & 511u);
        for (int k = 0; k < clusterLights; ++k) {
            int entryIndex = listStart + k;
            uint word = indexWord(entryIndex);
            int base = int((word >> uint((entryIndex & 3) * 8)) & 255u) * 5;
            Light light = makeLight(lightData[base], lightData[base + 1], lightData[base + 2], lightData[base + 3],
                                    lightData[base + 4]);
            result += shadeLight(light, normal, surfaceNormal, viewDir, albedo, metallic, roughness, F0, NdotV, a2,
                                 occlusion, false);
        }
        if (noLightBlend > 0.0)
            result = mix(result, unlitStart + ambientLight(vec3(0.7), albedo, metallic, roughness, F0, NdotV, occlusion),
                         noLightBlend);
    }

    vec3 envSpecular = vec3(0.0);
    if (unlit != 1)
        result += environmentLight(normal, surfaceNormal, viewDir, albedo, metallic, roughness, F0, NdotV, occlusion, envSpecular);

    if (lightHeatMap == 1) {
        // Lights per pixel: blue (1) through green and yellow to red (16 or more); gray where there is none
        float t = clamp(float(clusterLights) / 16.0, 0.0, 1.0);
        vec3 heat = clamp(vec3(1.5 - abs(4.0 * t - 3.0), 1.5 - abs(4.0 * t - 2.0), 1.5 - abs(4.0 * t - 1.0)), 0.0, 1.0);
        result = mix(result * 0.4, clusterLights == 0 ? vec3(0.15) : heat, 0.6);
    }

    if (fogMode != 0) {
        float dist = length(viewPos - FragPos);
        float fog = fogMode == 1 ? clamp((dist - fogStart) / (fogFinish - fogStart), 0.0, 1.0)
                                 : 1.0 - exp(-dist * dist * fogDensity * fogDensity);
        result = mix(result, fogColor, fog);
    }

    // Cut-out materials are opaque where they are not discarded
    float alpha = alphaMode == 1 ? 1.0 : diffuseSample.a;
    if (alphaToCoverage == 1)
        alpha = cutCoverage; // the draw is opaque: this alpha only sets the coverage of the samples
    float outAlpha = alpha * opacity;
    vec3 outColor = max(result, vec3(0.0));
#if defined(TRANSPARENT_SSR) && !defined(NO_SSR)
    if (useRefraction == 1 && refraction > 0.0) {
        vec2 screenUv = gl_FragCoord.xy * ssrTexel;
        float bgDepth = textureLod(opaqueDepthTexture, screenUv, 0.0).r;
        float fragZ = ssrViewZ(gl_FragCoord.z);
        float depthBehind = bgDepth < 1.0 ? max(fragZ - ssrViewZ(bgDepth), 0.0) : 4.0;
        float depthFactor = clamp(depthBehind * 0.25, 0.08, 1.0);
        vec3 viewN = ssrViewNormal * normal;
        vec2 refrUv = clamp(screenUv + viewN.xy * (refraction * 0.12 * depthFactor), vec2(0.001), vec2(0.999));
        // Fall back to un-offset UV if the offset lands on an object in front of this transparent surface
        float offsetDepth = textureLod(opaqueDepthTexture, refrUv, 0.0).r;
        if (offsetDepth < gl_FragCoord.z)
            refrUv = screenUv;
        vec3 refracted = clamp(textureLod(opaqueColorTexture, refrUv, 0.0).rgb, vec3(0.0), vec3(64.0));
        if (any(isnan(refracted)) || any(isinf(refracted)))
            refracted = vec3(0.0);
        // Keep specular reflections at full strength (un-faded by alpha) and compose the body over the refracted scene
        // as the blend would have: the surface's own color is its alpha's share, so the background is not tinted again
        // (tinting it by the albedo turned dark water opaque)
        vec3 body = max(outColor - envSpecular, vec3(0.0));
        float bodyAlpha = clamp(outAlpha, 0.0, 1.0);
        outColor = body * bodyAlpha + refracted * (1.0 - bodyAlpha) + max(envSpecular, vec3(0.0));
        outAlpha = 1.0;
    }
#endif
    FragColor = vec4(outColor, outAlpha);
    PrepassSurface = vec4(0.0);
#endif
    }
}
#endif
