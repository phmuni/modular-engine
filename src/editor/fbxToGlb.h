#pragma once
// Turns an FBX file into a .glb, once, as it is brought into the project: the engine itself reads only glTF and OBJ.
// Read with ufbx; everything is made right-handed, y up and in metres, whatever the file's axes and unit.
//
// What comes over: meshes (as triangles) with normals and texture coordinates, skeletons and skins (the four strongest
// bones of each vertex), every animation (its curves sampled 30 times a second), and materials as metallic-roughness
// ones, with their textures inside the .glb. What does not: blend shapes, lights, cameras, constraints and curves; the
// warnings say when something was left out.
// A skeleton rests where its skin was bound to it, not in the pose the file was saved in, and the scale some programs
// leave on it (Blender: 100) is taken into the places, so what is hung from a bone keeps its size.
// The same file always gives the same bytes.

#include <filesystem>
#include <string>
#include <vector>

struct FbxConversion {
  std::string error; // why nothing was written; "" when it was
  std::vector<std::string> warnings;
  int meshes = 0, materials = 0, textures = 0, joints = 0, clips = 0;
};

// Writes `to` (its folder must exist). Textures that are not inside the file are looked for beside it.
FbxConversion fbxToGlb(const std::filesystem::path &from, const std::filesystem::path &to);
