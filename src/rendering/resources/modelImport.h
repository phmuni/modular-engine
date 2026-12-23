#pragma once
// The `<model>.import.json` file beside a model: the material files its source materials are bound to, and the files
// whose animation clips it plays besides its own.

#include "rendering/resources/clipSharing.h"
#include <string>
#include <unordered_map>
#include <vector>

struct MtlMaterialData;

struct ModelImportEntry {
  int index = -1;
  std::string name;
  std::string file; // relative to assets/
};

// Reads `<modelDiskPath>.import.json` if present. Returns an empty list if absent or invalid.
std::vector<ModelImportEntry> readModelImport(const std::string &modelDiskPath);
// Writes them, keeping all else in the file (made if needed). False when it cannot be written.
bool writeModelImport(const std::string &modelDiskPath, const std::vector<ModelImportEntry> &entries);

// A file whose animation clips the model plays besides its own (ClipSharing): an entry of the import file's
// "animations", a path relative to assets/ or {"file": path, "name": clip, "bones": {source: target, or null for none}}
struct ModelAnimation {
  std::string file;
  ClipSharing::Options options;
};
std::vector<ModelAnimation> readModelAnimations(const std::string &modelDiskPath);
// Adds one to the import file, or takes it out, keeping all else in it (the file is made if needed). One that is there
// stays in its place, with these options. False when it cannot be written.
bool setModelAnimation(const std::string &modelDiskPath, const std::string &file, bool used,
                       const ClipSharing::Options &options = {});

// Matches entries from `<modelDiskPath>.import.json` against a model's source materials (index+name first, else name
// alone; unmatched entries log one warning and are skipped). Returns sourceMaterialIndex -> material file path.
std::unordered_map<int, std::string> resolveModelImport(const std::string &modelDiskPath,
                                                        const std::vector<MtlMaterialData> &mtlMaterials);
