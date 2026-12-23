// FBX files brought into the project become .glb files (editor/fbxToGlb.h). The fixture, made in Blender: a
// post 2 high and 0.4 wide, standing on the origin (z up, in Blender's own units), on two bones of 1, with one
// animation of a second that turns the upper one by 90 degrees, saved at its end (bent), and a material with an image
// beside the file.

#include "describe.h"
#include "editor/assetImport.h"
#include "editor/fbxToGlb.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/clipSampling.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stb_image/stb_image.h>

namespace fs = std::filesystem;

namespace {
fs::path fixture(const char *name) { return EngineConfig::resolveAsset(std::string("../tests/fixtures/fbx/") + name); }

std::string bytesOf(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

glm::vec3 placeOf(const MeshAnimation &animation, const AnimationClip &clip, float time, const std::string &bone) {
  std::vector<NodePose> pose;
  ClipSampling::sample(animation, clip, time, pose);
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(animation.skeleton, pose, globals, joints);
  const int node = findSkeletonNode(animation.skeleton, bone);
  return node >= 0 ? glm::vec3(globals[node] * glm::vec4(0, 1, 0, 1)) : glm::vec3(1e6f); // along the bone, one on
}

bool mentions(const std::vector<std::string> &list, const std::string &part) {
  return std::any_of(list.begin(), list.end(),
                     [&](const std::string &text) { return text.find(part) != std::string::npos; });
}
} // namespace

TEST_CASE(fbx_becomes_a_glb_in_metres_with_y_up) {
  const fs::path folder = testing::tempDir("fbx_convert"), made = folder / "post.glb";
  const FbxConversion result = fbxToGlb(fixture("post.fbx"), made);
  CHECK_EQ(result.error, std::string());
  CHECK(result.warnings.empty());
  CHECK_EQ(result.meshes, 1);
  CHECK_EQ(result.joints, 2);
  CHECK_EQ(result.clips, 1);
  CHECK_EQ(result.textures, 1);

  const MeshData data = Mesh::parse(made.string());
  CHECK_EQ(data.indices.size() >= 36, true);
  CHECK_EQ(data.materials.size(), size_t(1));
  CHECK_EQ(data.images.size(), size_t(1));
  CHECK_NEAR(data.boundsCenter, glm::vec3(0, 1, 0), 1e-3f);
  CHECK(data.animation != nullptr);
  if (!data.animation || data.animation->clips.empty())
    return;
  CHECK_EQ(data.animation->clips[0].name, std::string("RigAction")); // Blender's "Rig|RigAction"
  // At rest as it was modelled, not bent as it was saved; and no scale left on what things are hung from
  const int tip = findSkeletonNode(data.animation->skeleton, "Tip");
  CHECK(tip >= 0);
  if (tip < 0)
    return;
  CHECK_NEAR(glm::vec3(data.animation->restGlobals[tip] * glm::vec4(0, 1, 0, 1)), glm::vec3(0, 2, 0), 1e-3f);
  const AnimationClip &clip = data.animation->clips[0];
  CHECK_NEAR(clip.duration, 1.0f, 1e-3f);
  CHECK_NEAR(placeOf(*data.animation, clip, 0.0f, "Tip"), glm::vec3(0, 2, 0), 1e-3f);
  // Bent by 90 degrees at the middle, half of that halfway
  const glm::vec3 half = placeOf(*data.animation, clip, 0.5f, "Tip"), end = placeOf(*data.animation, clip, 1.0f, "Tip");
  CHECK_NEAR(end.y, 1.0f, 1e-3f);
  CHECK_NEAR(glm::length(glm::vec2(end.x, end.z)), 1.0f, 1e-3f);
  CHECK_NEAR(half.y, 1.0f + std::sqrt(0.5f), 1e-2f);

  // The same file gives the same bytes
  fbxToGlb(fixture("post.fbx"), folder / "again.glb");
  CHECK(bytesOf(made) == bytesOf(folder / "again.glb"));
}

TEST_CASE(fbx_is_drawn_and_animated_once_brought_in) {
  const std::string made = testing::tempDir("fbx_drawn") + "/post.glb";
  CHECK_EQ(fbxToGlb(fixture("post.fbx"), made).error, std::string());
  GameEntity post = engine.create("Post", Desc(made));
  CHECK_EQ(post.clips().size(), size_t(1));
  post.play(post.clips()[0], 0.0f, false);
  steps.seconds(0.9f, [=] { CHECK_EQ(post.clips().size(), size_t(1)); });
}

TEST_CASE(fbx_dropped_on_the_editor_leaves_a_glb_in_the_project) {
  const fs::path assets = testing::tempDir("fbx_assets"), outside = testing::tempDir("fbx_outside");
  fs::copy_file(fixture("post.fbx"), outside / "post.FBX"); // without its image
  const AssetImport first = importIntoAssets({(outside / "post.FBX").string()}, assets.string(), "models");
  CHECK_EQ(first.imported[0], std::string("models/post.glb"));
  CHECK(mentions(first.warnings, "paint.png"));
  CHECK(!fs::exists(assets / "models" / "post.FBX"));
  // Again: nothing to copy. With its image: another file, another name.
  CHECK_EQ(importIntoAssets({(outside / "post.FBX").string()}, assets.string(), "models").filesCopied, 0);
  fs::create_directories(outside / "textures");
  fs::copy_file(fixture("paint.png"), outside / "textures" / "paint.png");
  const AssetImport painted = importIntoAssets({(outside / "post.FBX").string()}, assets.string(), "models");
  CHECK(painted.warnings.empty());
  CHECK_EQ(painted.imported[0], std::string("models/post 2.glb"));

  // In a folder brought whole, where it would have been; and one that is in the project already gets its .glb beside it
  const fs::path pack = testing::tempDir("fbx_pack") + "/pack";
  fs::create_directories(pack / "inner");
  fs::copy_file(fixture("post.fbx"), pack / "inner" / "post.fbx");
  std::ofstream(pack / "notes.txt") << "notes";
  const AssetImport whole = importIntoAssets({pack.string()}, assets.string(), "");
  CHECK_EQ(whole.imported[0], std::string("pack"));
  CHECK(fs::exists(assets / "pack" / "inner" / "post.glb"));
  CHECK(!fs::exists(assets / "pack" / "inner" / "post.fbx"));
  CHECK(fs::exists(assets / "pack" / "notes.txt"));
  fs::create_directories(assets / "here");
  fs::copy_file(fixture("post.fbx"), assets / "here" / "post.fbx");
  const AssetImport inside = importIntoAssets({(assets / "here" / "post.fbx").string()}, assets.string(), "");
  CHECK_EQ(inside.imported[0], std::string("here/post.glb"));
  CHECK(fs::exists(assets / "here" / "post.fbx")); // the person's own file stays
}

// A cube on six bones that all move every vertex, with two materials, one of them with a .tga that has to be made a
// .png
TEST_CASE(fbx_with_many_weights_and_materials) {
  const fs::path folder = testing::tempDir("fbx_mixed");
  stbi_set_flip_vertically_on_load_thread(0);
  const FbxConversion result = fbxToGlb(fixture("mixed.fbx"), folder / "a.glb");
  stbi_set_flip_vertically_on_load_thread(1); // as the engine's loaders leave it
  fbxToGlb(fixture("mixed.fbx"), folder / "b.glb");
  CHECK_EQ(result.error, std::string());
  CHECK_EQ(result.materials, 2);
  CHECK_EQ(result.textures, 1);
  const std::string made = bytesOf(folder / "a.glb");
  CHECK(made == bytesOf(folder / "b.glb"));
  const size_t png = made.find("\x89PNG");
  CHECK(png != std::string::npos);
  if (png == std::string::npos)
    return;
  int width = 0, height = 0, channels = 0;
  stbi_set_flip_vertically_on_load_thread(0);
  stbi_uc *pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc *>(made.data() + png),
                                          static_cast<int>(made.size() - png), &width, &height, &channels, 4);
  CHECK(pixels != nullptr);
  if (pixels) {
    CHECK(pixels[0] > 200 && pixels[2] < 50); // red on top
    const stbi_uc *last = pixels + (width * height - 1) * 4;
    CHECK(last[2] > 200 && last[0] < 50);
  }
  stbi_image_free(pixels);
  const MeshData data = Mesh::parse((folder / "a.glb").string());
  CHECK_EQ(data.submeshes.size() >= 2, true);
  CHECK_EQ(data.skin.size(), data.vertices.size());
  CHECK_NEAR(data.boundsCenter, glm::vec3(0, 0.5f, 0), 1e-3f); // the weights left still add to one
}

// The folder's own .glb keeps its name, whichever is found first
TEST_CASE(fbx_in_a_folder_never_takes_another_files_name) {
  const fs::path assets = testing::tempDir("fbx_names_assets"), pack = fs::path(testing::tempDir("fbx_names")) / "pack";
  fs::create_directories(pack);
  fs::copy_file(fixture("post.fbx"), pack / "hero.fbx");
  std::ofstream(pack / "hero.glb", std::ios::binary) << "mine";
  importIntoAssets({pack.string()}, assets.string(), "");
  CHECK_EQ(bytesOf(assets / "pack" / "hero.glb"), std::string("mine"));
  CHECK(fs::exists(assets / "pack" / "hero 2.glb"));
}

TEST_CASE(fbx_that_is_broken_is_refused) {
  const fs::path assets = testing::tempDir("fbx_broken_assets"), outside = testing::tempDir("fbx_broken");
  const std::string whole = bytesOf(fixture("post.fbx"));
  std::ofstream(outside / "empty.fbx", std::ios::binary);
  std::ofstream(outside / "text.fbx", std::ios::binary) << "not a model at all";
  std::ofstream(outside / "cut.fbx", std::ios::binary) << whole.substr(0, whole.size() / 2);
  const AssetImport result = importIntoAssets(
      {(outside / "empty.fbx").string(), (outside / "text.fbx").string(), (outside / "cut.fbx").string()},
      assets.string(), "");
  for (const std::string &imported : result.imported)
    CHECK(imported.empty());
  CHECK_EQ(result.warnings.size(), size_t(3));
  CHECK(fs::is_empty(assets));
}
