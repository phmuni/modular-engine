#pragma once
// Extracting a model's materials and embedded textures into standalone files, linked to it by its import file
// (rendering/resources/modelImport.h).

#include "gpu/gpu.h"
#include "rendering/resources/decodedImage.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class ResourceSystem;

struct ExtractResult {
  int texturesWritten = 0;
  int texturesKept = 0;
  int materialsWritten = 0;
  int materialsKept = 0;
  std::vector<std::string> warnings;
};

// Extracts embedded textures (glTF/GLB) to `<dir>/<stem>_textures/`, writes material files to
// `<dir>/<stem>_materials/`, and writes/merges `<modelPath>.import.json`. Existing files and existing link entries are
// never overwritten.
ExtractResult extractModel(ResourceSystem &resources, const std::string &modelPath);

// One of a model's materials: its index and name in the model file, and the material drawn with (the shared one of the
// file it is linked to, if any)
struct SourceMaterial {
  int index = -1;
  std::string name;
  uint32_t handle = 0;
};

// The materials some part of the model uses, in the file's order. Loads the model when it is not yet.
std::vector<SourceMaterial> sourceMaterials(ResourceSystem &resources, const std::string &modelPath);

// The material file of one of a model's materials (its index in the model file), relative to assets/: the one it is
// linked to, or a new one, written with its textures and linked as extractModel does, with the loaded instances of the
// model switched to it. "" when it could not be written.
std::string extractMaterial(ResourceSystem &resources, const std::string &modelPath, int index);

// The files of those of `textures` that are inside a mesh's model file, written when not there yet, and how each is
// read.
// An empty `file`: it could not be written.
struct ExtractedTexture {
  std::string file; // on disk
  TextureKind kind = TextureKind::Color;
};
std::unordered_map<gpu::Texture, ExtractedTexture> extractTextures(ResourceSystem &resources, uint32_t mesh,
                                                                   const std::vector<gpu::Texture> &textures);
