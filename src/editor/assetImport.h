#pragma once
// Files and folders brought into the project from outside it (dropped on the window from Finder or Explorer): copied
// into a folder of the assets with what they need to work. No window or GPU, so it can be tested.
//
//   a folder        copied whole, under its own name
//   a .gltf         into a folder named after it, with the buffers and images its "uri"s name (kept where they are
//                   relative to it, so the links still hold)
//   an .obj         into a folder named after it, with its .mtl files and the textures they name
//   an .fbx         turned into a .glb called like it, with its textures inside (fbxToGlb.h); the .fbx stays outside.
//   One
//                   in a dropped folder is turned into a .glb where it would have been.
//   anything else   the file alone
//
// A file the same as one already there (same name, same bytes) is not copied again; one with the name of another is
// copied as "<name> 2" (3, ...). Something already inside the assets folder is not copied: it is used where it is
// (an .fbx gets its .glb beside it).

#include <string>
#include <vector>

struct AssetImport {
  // What each source became, relative to the assets folder ("models/crate/crate.gltf", "textures/bricks"): the model
  // file itself for a model brought with its files. Empty for a source that could not be brought in.
  std::vector<std::string> imported;
  std::vector<std::string> warnings; // a file a model names that is not there, a copy that failed
  int filesCopied = 0;               // not counting those reused
};

// Brings `sources` (paths on disk) into `folder`, a folder relative to `assetsRoot` (the assets folder on disk; ""
// for its top). The folder is made if needed.
AssetImport importIntoAssets(const std::vector<std::string> &sources, const std::string &assetsRoot,
                             const std::string &folder);
