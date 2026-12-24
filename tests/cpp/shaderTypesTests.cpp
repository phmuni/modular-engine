// What the engine gives the shaders (rendering/shaderTypes.h) against what the shaders read: each structure's members,
// where each of them is and how big the whole is, taken from the compiled shaders.

#include "foundation/config.h"
#include "gpu/shaderCompiler.h"
#include "rendering/shaderTypes.h"
#include "testing.h"
#include <cstddef>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {
struct Member {
  std::string name;
  size_t offset;
};
struct Layout {
  const char *type;
  const char *file;    // of assets/shaders, where the structure is read
  const char *name;    // there
  const char *defines; // the file is compiled with, one at most
  size_t size;
  std::vector<Member> members;
};

#define MEMBER(name) {#name, offsetof(T, name)}
#define LAYOUT(type, file, name, defines, ...)                                                                         \
  [] {                                                                                                                 \
    using T = shaders::type;                                                                                           \
    return Layout{#type, file, name, defines, sizeof(T), {__VA_ARGS__}};                                               \
  }()

std::vector<Layout> layouts() {
  return {
      LAYOUT(LightData, "surface.frag", "LightData", "", MEMBER(position), MEMBER(inverseRange), MEMBER(radiance),
             MEMBER(toLight), MEMBER(coneScale), MEMBER(coneOffset), MEMBER(shadowFar), MEMBER(shadowSlot),
             MEMBER(bakedShadow)),
      LAYOUT(LampData, "surface.frag", "LampData", "", MEMBER(place), MEMBER(radiance)),
      LAYOUT(CascadeData, "surface.frag", "CascadeData", "", MEMBER(matrix), MEMBER(end), MEMBER(texel)),
      LAYOUT(SkyLightData, "surface.frag", "SkyLightData", "", MEMBER(mode), MEMBER(irradiance), MEMBER(reflections),
             MEMBER(turn), MEMBER(color)),
      LAYOUT(ProbeData, "surface.frag", "ProbeData", "", MEMBER(center), MEMBER(blend), MEMBER(low), MEMBER(intensity),
             MEMBER(high), MEMBER(reflections), MEMBER(irradiance), MEMBER(followsBox)),
      LAYOUT(LightVolumeData, "surface.frag", "LightVolumeData", "", MEMBER(low), MEMBER(blend), MEMBER(high),
             MEMBER(intensity), MEMBER(points), MEMBER(light), MEMBER(flickers)),
      LAYOUT(LightmapData, "surface.frag", "LightmapData", "", MEMBER(texture), MEMBER(intensity), MEMBER(firstFlicker),
             MEMBER(firstFlickerLayer), MEMBER(flickerLayers)),
      LAYOUT(FogData, "surface.frag", "FogData", "", MEMBER(color), MEMBER(mode), MEMBER(start), MEMBER(end),
             MEMBER(density)),
      LAYOUT(AirData, "surface.frag", "AirData", "", MEMBER(density), MEMBER(height), MEMBER(falloff), MEMBER(reach)),
      LAYOUT(FrameData, "surface.frag", "FrameData", "", MEMBER(view), MEMBER(projection), MEMBER(viewProjection),
             MEMBER(eye), MEMBER(time), MEMBER(forward), MEMBER(gammaCorrect), MEMBER(pixel), MEMBER(directionalLights),
             MEMBER(lamps), MEMBER(lampDetails), MEMBER(clusters), MEMBER(clusterLamps), MEMBER(joints), MEMBER(probes),
             MEMBER(directionalCount), MEMBER(plainAmbient), MEMBER(showLightCounts), MEMBER(clusterTiles),
             MEMBER(clusterSlices), MEMBER(cascades), MEMBER(sunShadows), MEMBER(pointShadows), MEMBER(sunHasShadow),
             MEMBER(pointShadowTexel), MEMBER(ambient), MEMBER(skyBlend), MEMBER(skies), MEMBER(brdf),
             MEMBER(lastReflectionLevel), MEMBER(lightVolumeCount), MEMBER(volumes), MEMBER(lightmaps),
             MEMBER(lightFlickers), MEMBER(fog), MEMBER(air), MEMBER(ambientOcclusion), MEMBER(reflections),
             MEMBER(opaqueColor), MEMBER(opaqueDepth), MEMBER(textureBias), MEMBER(reflectionReach),
             MEMBER(reflectionThickness), MEMBER(reflectionRoughest), MEMBER(reflectionIntensity), MEMBER(near)),
      LAYOUT(Instance, "surface.frag", "Instance", "", MEMBER(model), MEMBER(normal), MEMBER(firstJoint),
             MEMBER(probes), MEMBER(lightmap)),
      LAYOUT(MaterialData, "surface.frag", "MaterialData", "", MEMBER(baseColor), MEMBER(emission), MEMBER(metallic),
             MEMBER(roughness), MEMBER(occlusionStrength), MEMBER(heightScale), MEMBER(refraction), MEMBER(flags),
             MEMBER(diffuse), MEMBER(normal), MEMBER(emissionMap), MEMBER(metallicRoughness), MEMBER(occlusion),
             MEMBER(height)),
      LAYOUT(Draw, "surface.frag", "Draw", "", MEMBER(pass), MEMBER(instances), MEMBER(material), MEMBER(vertices),
             MEMBER(skins), MEMBER(lightmapUvs), MEMBER(extra), MEMBER(opacity), MEMBER(alphaCutoff), MEMBER(coverage)),
      LAYOUT(ImpostorBox, "surface.frag", "ImpostorBox", "IMPOSTOR", MEMBER(center), MEMBER(extent)),
      LAYOUT(CaptureData, "surface.frag", "CaptureData", "IMPOSTOR_CAPTURE", MEMBER(depth), MEMBER(emission)),
      LAYOUT(TerrainData, "terrain.vert", "TerrainData", "TERRAIN", MEMBER(squares), MEMBER(corner), MEMBER(spacing),
             MEMBER(eye), MEMBER(away), MEMBER(reach), MEMBER(height), MEMBER(samples), MEMBER(lastLevel),
             MEMBER(heights), MEMBER(weights), MEMBER(colors), MEMBER(normals), MEMBER(layers), MEMBER(tiles)),
      LAYOUT(Before, "motion.vert", "Before", "", MEMBER(model), MEMBER(firstJoint)),
      LAYOUT(MotionData, "motion.vert", "MotionData", "", MEMBER(viewProjection), MEMBER(beforeViewProjection),
             MEMBER(beforeJoints), MEMBER(before), MEMBER(custom), MEMBER(beforeTime)),
      LAYOUT(Particle, "particle.vert", "Particle", "", MEMBER(position), MEMBER(color), MEMBER(size)),
      LAYOUT(TrailVertex, "trail.vert", "TrailVertex", "", MEMBER(position), MEMBER(color), MEMBER(across)),
      LAYOUT(ParticlePush, "particle.vert", "Push", "", MEMBER(pass), MEMBER(particles), MEMBER(scale),
             MEMBER(lensRadius), MEMBER(lensPosition), MEMBER(lensMaxMagnification), MEMBER(count)),
      LAYOUT(TrailPush, "trail.vert", "Push", "", MEMBER(pass), MEMBER(vertices)),
      LAYOUT(WindowPush, "imgui.vert", "Push", "", MEMBER(vertices), MEMBER(origin), MEMBER(size), MEMBER(picture)),
      LAYOUT(UiGradient, "ui.frag", "UiGradient", "GRADIENT", MEMBER(kind), MEMBER(repeats), MEMBER(from),
             MEMBER(along), MEMBER(stops), MEMBER(positions), MEMBER(colors)),
      LAYOUT(UiPush, "ui.vert", "Push", "", MEMBER(toClip), MEMBER(vertices), MEMBER(gradient), MEMBER(move),
             MEMBER(picture), MEMBER(clip), MEMBER(inside)),
      LAYOUT(UiCopyPush, "uiCopy.frag", "Push", "", MEMBER(source), MEMBER(mask), MEMBER(clip), MEMBER(from),
             MEMBER(size), MEMBER(opacity)),
      LAYOUT(UiColorsPush, "uiColors.frag", "Push", "", MEMBER(colors), MEMBER(source)),
      LAYOUT(UiBlurPush, "uiBlur.frag", "Push", "", MEMBER(source), MEMBER(texel), MEMBER(low), MEMBER(high),
             MEMBER(weights)),
      LAYOUT(UiShadowPush, "uiShadow.frag", "Push", "", MEMBER(source), MEMBER(move), MEMBER(low), MEMBER(high),
             MEMBER(color)),
      LAYOUT(Sky, "skybox.frag", "Sky", "", MEMBER(panorama), MEMBER(color), MEMBER(rotation)),
      LAYOUT(SkyboxPush, "skybox.frag", "Push", "", MEMBER(inverseViewProjection), MEMBER(skies), MEMBER(blend),
             MEMBER(gammaCorrect)),
      LAYOUT(EditorGridPush, "editorGrid.frag", "Push", "", MEMBER(inverseViewProjection), MEMBER(eye),
             MEMBER(gammaCorrect)),
      LAYOUT(AoPush, "gtao.frag", "Push", "", MEMBER(projInfo), MEMBER(depth), MEMBER(depthScale), MEMBER(radius),
             MEMBER(intensity), MEMBER(noise), MEMBER(sampleCount), MEMBER(samples), MEMBER(maxReach), MEMBER(slices),
             MEMBER(steps), MEMBER(frame)),
      LAYOUT(TexturePush, "ssaoBlur.frag", "Push", "", MEMBER(image)),
      LAYOUT(SsrData, "ssr.frag", "SsrData", "", MEMBER(projection), MEMBER(viewToPreviousClip), MEMBER(depth),
             MEMBER(surface), MEMBER(previous), MEMBER(depthScale), MEMBER(steps), MEMBER(reach), MEMBER(thickness),
             MEMBER(roughest), MEMBER(intensity), MEMBER(near), MEMBER(frame)),
      LAYOUT(SsrUpsamplePush, "ssrUpsample.frag", "Push", "", MEMBER(reflections), MEMBER(depthRoughness),
             MEMBER(depth), MEMBER(depthInfo), MEMBER(depthScale), MEMBER(roughest)),
      LAYOUT(TaaPush, "taa.frag", "Push", "", MEMBER(reproject), MEMBER(scene), MEMBER(depth), MEMBER(motion),
             MEMBER(history), MEMBER(previousDepth), MEMBER(depthInfo), MEMBER(previousDepthInfo), MEMBER(shift),
             MEMBER(size)),
      LAYOUT(VolumetricFogPush, "volumetricFog.frag", "Push", "", MEMBER(pass), MEMBER(tiles), MEMBER(tileLamps),
             MEMBER(depth), MEMBER(steps), MEMBER(color), MEMBER(forward), MEMBER(ambient), MEMBER(turn)),
      LAYOUT(VolumetricFogBlurPush, "volumetricFogBlur.frag", "Push", "", MEMBER(fog), MEMBER(fogDepth),
             MEMBER(sceneDepth), MEMBER(depthInfo)),
      LAYOUT(BloomDownsamplePush, "bloomDownsample.comp", "Push", "", MEMBER(source), MEMBER(target), MEMBER(texel),
             MEMBER(pixel), MEMBER(prefilter), MEMBER(threshold), MEMBER(knee)),
      LAYOUT(BloomUpsamplePush, "bloomUpsample.comp", "Push", "", MEMBER(source), MEMBER(larger), MEMBER(target),
             MEMBER(texel), MEMBER(pixel)),
      LAYOUT(TonemapPush, "tonemap.frag", "Push", "", MEMBER(scene), MEMBER(bloom), MEMBER(bloomStrength),
             MEMBER(sharpening), MEMBER(gammaCorrect)),
      LAYOUT(CompositePush, "composite.frag", "Push", "", MEMBER(display), MEMBER(bloom), MEMBER(bloomStrength),
             MEMBER(gammaCorrect)),
      LAYOUT(FxaaPush, "fxaa.frag", "Push", "", MEMBER(source), MEMBER(texel)),
      LAYOUT(FsrEasuPush, "fsrEasu.frag", "Push", "", MEMBER(source), MEMBER(inputSize), MEMBER(outputSize)),
      LAYOUT(FsrRcasPush, "fsrRcas.frag", "Push", "", MEMBER(source), MEMBER(sharpness)),
      LAYOUT(IblEquirectPush, "iblEquirect.frag", "Push", "", MEMBER(panorama), MEMBER(face), MEMBER(toLinear)),
      LAYOUT(IblIrradiancePush, "iblIrradiance.frag", "Push", "", MEMBER(environment), MEMBER(face),
             MEMBER(environmentSize)),
      LAYOUT(IblPrefilterPush, "iblPrefilter.frag", "Push", "", MEMBER(environment), MEMBER(face), MEMBER(roughness),
             MEMBER(environmentSize), MEMBER(targetSize)),
  };
}

bool readShaderFile(const std::string &name, std::string &text) {
  std::ifstream file(EngineConfig::resolvePath("../assets/shaders/" + name), std::ios::binary);
  text.assign(std::istreambuf_iterator<char>(file), {});
  return static_cast<bool>(file);
}

// The structures of a compiled shader that have a place in memory, by name
struct Compiled {
  struct Struct {
    std::vector<Member> members;
    size_t stride = 0; // in an array of them; 0: there is none
  };
  std::map<std::string, Struct> structs;
};

Compiled reflect(const std::vector<uint32_t> &spirv) {
  enum : uint32_t {
    kName = 5,
    kMemberName = 6,
    kTypeArray = 28,
    kTypeRuntimeArray = 29,
    kDecorate = 71,
    kMemberDecorate = 72
  };
  enum : uint32_t { kArrayStride = 6, kOffset = 35 };
  std::map<uint32_t, std::string> names;
  std::map<uint32_t, std::map<uint32_t, std::string>> memberNames;
  std::map<uint32_t, std::map<uint32_t, size_t>> offsets;
  std::map<uint32_t, uint32_t> strides, elements;
  const auto text = [&](size_t word) { return std::string(reinterpret_cast<const char *>(&spirv[word])); };
  for (size_t at = 5; at < spirv.size() && spirv[at] >> 16 > 0; at += spirv[at] >> 16) {
    const uint32_t *word = &spirv[at];
    switch (word[0] & 0xffffu) {
    case kName:
      names[word[1]] = text(at + 2);
      break;
    case kMemberName:
      memberNames[word[1]][word[2]] = text(at + 3);
      break;
    case kDecorate:
      if (word[2] == kArrayStride)
        strides[word[1]] = word[3];
      break;
    case kMemberDecorate:
      if (word[3] == kOffset)
        offsets[word[1]][word[2]] = word[4];
      break;
    case kTypeArray:
    case kTypeRuntimeArray:
      elements[word[1]] = word[2];
      break;
    default:
      break;
    }
  }
  Compiled compiled;
  for (const auto &[id, members] : offsets) {
    Compiled::Struct &found = compiled.structs[names[id]];
    found.members.clear();
    for (const auto &[index, offset] : members)
      found.members.push_back({memberNames[id][index], offset});
  }
  for (const auto &[array, element] : elements)
    if (strides.count(array) && offsets.count(element))
      compiled.structs[names[element]].stride = strides[array];
  return compiled;
}
} // namespace

TEST_CASE(shader_types_are_laid_out_as_the_shaders_read_them) {
  std::map<std::string, Compiled> compiled; // by file and defines
  for (const Layout &layout : layouts()) {
    const std::string key = std::string(layout.file) + " " + layout.defines;
    if (!compiled.count(key)) {
      gpu::ShaderSource source;
      source.stage = key.find(".vert") != std::string::npos   ? gpu::Stage::Vertex
                     : key.find(".comp") != std::string::npos ? gpu::Stage::Compute
                                                              : gpu::Stage::Fragment;
      source.name = layout.file;
      source.defines = shaders::constants() + (*layout.defines ? std::string("#define ") + layout.defines + "\n" : "");
      CHECK(readShaderFile(layout.file, source.text));
      const gpu::CompiledShader shader = gpu::compileShader(source, readShaderFile, true);
      CHECK_EQ(shader.errors, std::string());
      compiled[key] = reflect(shader.spirv);
    }
    const auto found = compiled[key].structs.find(layout.name);
    if (found == compiled[key].structs.end()) {
      testing::context().fail(key + " does not read a " + layout.type);
      continue;
    }
    const std::vector<Member> &theirs = found->second.members;
    std::string wrong;
    if (theirs.size() != layout.members.size())
      wrong = "has " + std::to_string(theirs.size()) + " members, not " + std::to_string(layout.members.size());
    for (size_t i = 0; wrong.empty() && i < theirs.size(); ++i)
      if (theirs[i].name != layout.members[i].name || theirs[i].offset != layout.members[i].offset)
        wrong = "has '" + theirs[i].name + "' at " + std::to_string(theirs[i].offset) + " where the engine has '" +
                layout.members[i].name + "' at " + std::to_string(layout.members[i].offset);
    if (wrong.empty() && found->second.stride > 0 && found->second.stride != layout.size)
      wrong = "is " + std::to_string(found->second.stride) + " bytes, not " + std::to_string(layout.size);
    if (!wrong.empty())
      testing::context().fail(std::string(layout.type) + " in " + layout.file + " " + wrong);
  }
}
