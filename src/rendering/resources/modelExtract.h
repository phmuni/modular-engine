#pragma once
// Extracting a model's materials and embedded textures into standalone files, plus reading the `<model>.import.json`
// link file that binds a model's source materials to those material files.

#include <string>
#include <unordered_map>
#include <vector>

class ResourceSystem;
struct MtlMaterialData;

struct ExtractResult {
  int texturesWritten = 0;
  int texturesKept = 0;
  int materialsWritten = 0;
  int materialsKept = 0;
  std::vector<std::string> warnings;
};

struct ModelImportEntry {
  int index = -1;
  std::string name;
  std::string file; // relative to assets/
};

// Extracts embedded textures (glTF/GLB) to `<dir>/<stem>_textures/`, writes material files to
// `<dir>/<stem>_materials/`, and writes/merges `<modelPath>.import.json`. Existing files and existing link entries are
// never overwritten.
ExtractResult extractModel(ResourceSystem &resources, const std::string &modelPath);

// Reads `<modelDiskPath>.import.json` if present. Returns an empty list if absent or invalid.
std::vector<ModelImportEntry> readModelImport(const std::string &modelDiskPath);

// Matches entries from `<modelDiskPath>.import.json` against a model's source materials (index+name first, else name
// alone; unmatched entries log one warning and are skipped). Returns sourceMaterialIndex -> material file path.
std::unordered_map<int, std::string> resolveModelImport(const std::string &modelDiskPath,
                                                        const std::vector<MtlMaterialData> &mtlMaterials);
