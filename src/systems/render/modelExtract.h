#pragma once
// Extracting a model's materials and embedded textures into standalone files, linked to it by its import file
// (rendering/resources/modelImport.h).

#include <string>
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
