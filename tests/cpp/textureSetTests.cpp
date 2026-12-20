// Phase 5 tests: texture set matching by filename (Poly Haven, ambientCG, Substance, Blender-ish), packing separate
// roughness/gloss and metallic into `_mr.png`, flipping DirectX normal green channels, and filling a material file.

#include "components/model.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "rendering/resources/material.h"
#include "rendering/resources/textureSets.h"
#include "systems/materialFile.h"
#include "systems/resourceSystem.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <stb_image/stb_image.h>
#include <stb_image/stb_image_write.h>
#include <vector>

namespace fs = std::filesystem;

namespace {
void writePng(const std::string &path, int w, int h, int comp, const std::vector<unsigned char> &pixels) {
  std::vector<uint8_t> encoded;
  auto sink = [](void *ctx, void *data, int size) {
    auto *out = static_cast<std::vector<uint8_t> *>(ctx);
    const auto *bytes = static_cast<const uint8_t *>(data);
    out->insert(out->end(), bytes, bytes + size);
  };
  CHECK(stbi_write_png_to_func(sink, &encoded, w, h, comp, pixels.data(), w * comp) != 0);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
}

void writeSolidPng(const std::string &path, int w, int h, unsigned char r, unsigned char g, unsigned char b) {
  std::vector<unsigned char> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  for (size_t i = 0; i < px.size(); i += 3) {
    px[i + 0] = r;
    px[i + 1] = g;
    px[i + 2] = b;
  }
  writePng(path, w, h, 3, px);
}

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

const Material &materialOf(Engine &engine, const GameEntity &entity, size_t part = 0) {
  return resourcesOf(engine).getMaterial(engine.get<Model>(entity.id()).materialHandles.at(part));
}
} // namespace

TEST_CASE(texture_set_names) {
  struct Row {
    const char *file;
    TextureSetSlot slot;
    const char *set;
  };
  const Row table[] = {
      // Poly Haven
      {"brick_wall_diff_2k.jpg", TextureSetSlot::Diffuse, "brick_wall"},
      {"brick_wall_nor_gl_2k.png", TextureSetSlot::NormalGL, "brick_wall"},
      {"brick_wall_nor_dx_2k.png", TextureSetSlot::NormalDX, "brick_wall"},
      {"brick_wall_rough_2k.png", TextureSetSlot::Roughness, "brick_wall"},
      {"brick_wall_arm_2k.png", TextureSetSlot::Orm, "brick_wall"},
      {"brick_wall_ao_2k.png", TextureSetSlot::Occlusion, "brick_wall"},
      {"brick_wall_disp_2k.png", TextureSetSlot::Height, "brick_wall"},
      // ambientCG
      {"Bricks076C_1K-PNG_Color.png", TextureSetSlot::Diffuse, "bricks076c"},
      {"Bricks076C_1K-PNG_NormalGL.png", TextureSetSlot::NormalGL, "bricks076c"},
      {"Bricks076C_1K-PNG_NormalDX.png", TextureSetSlot::NormalDX, "bricks076c"},
      {"Bricks076C_1K-PNG_Roughness.png", TextureSetSlot::Roughness, "bricks076c"},
      {"Bricks076C_1K-PNG_AmbientOcclusion.png", TextureSetSlot::Occlusion, "bricks076c"},
      {"Bricks076C_1K-PNG_Displacement.png", TextureSetSlot::Height, "bricks076c"},
      {"Bricks076C_1K-PNG_Metalness.png", TextureSetSlot::Metallic, "bricks076c"},
      // Substance
      {"Knight_BaseColor.png", TextureSetSlot::Diffuse, "knight"},
      {"Knight_Normal.png", TextureSetSlot::NormalGL, "knight"},
      {"Knight_Roughness.png", TextureSetSlot::Roughness, "knight"},
      {"Knight_Metallic.png", TextureSetSlot::Metallic, "knight"},
      {"Knight_OcclusionRoughnessMetallic.png", TextureSetSlot::Orm, "knight"},
      {"Knight_Height.png", TextureSetSlot::Height, "knight"},
      {"Knight_Opacity.png", TextureSetSlot::Ignored, "knight"},
      {"Knight_Emissive.png", TextureSetSlot::Emission, "knight"},
      // Blender-ish
      {"rock_albedo.png", TextureSetSlot::Diffuse, "rock"},
      {"rock_normal.png", TextureSetSlot::NormalGL, "rock"},
      {"rock_gloss.png", TextureSetSlot::Gloss, "rock"},
  };
  for (const Row &r : table) {
    const TextureFileMatch m = classifyTextureFile(r.file);
    CHECK(m.slot == r.slot);
    CHECK_EQ(m.setName, std::string(r.set));
  }

  // Two sets in one folder are told apart; two files for one slot -> first sorted name wins, other is reported
  const std::vector<std::string> folder = {
      "/dir/wood_diffuse.png", "/dir/wood_albedo.png", "/dir/wood_rough.png",
      "/dir/stone_color.png",  "/dir/stone_normal.png", "/dir/stone_bump.png",
  };
  const std::vector<TextureSet> sets = matchTextureSet(folder);
  CHECK_EQ(sets.size(), size_t(2));
  // Sorted map order: "stone" then "wood"
  CHECK_EQ(sets[0].name, std::string("stone"));
  CHECK_EQ(sets[0].diffuse, std::string("/dir/stone_color.png"));
  CHECK_EQ(sets[0].normal, std::string("/dir/stone_normal.png"));
  CHECK_EQ(sets[0].height, std::string("/dir/stone_bump.png")); // a bump map is a height map
  CHECK(sets[0].ignored.empty());

  CHECK_EQ(sets[1].name, std::string("wood"));
  CHECK_EQ(sets[1].diffuse, std::string("/dir/wood_albedo.png")); // "wood_albedo" < "wood_diffuse"
  CHECK_EQ(sets[1].roughness, std::string("/dir/wood_rough.png"));
  CHECK_EQ(sets[1].duplicates.size(), size_t(1));
  CHECK_EQ(sets[1].duplicates[0], std::string("/dir/wood_diffuse.png"));
}

TEST_CASE(texture_set_packs_roughness_and_metallic) {
  const std::string dir = testing::tempDir("texture_set_pack");
  const std::string glossPath = dir + "/metal_gloss.png";
  const std::string metalPath = dir + "/metal_metallic.png";
  // 2x2 gloss (value 200 -> roughness 55) and 4x4 metallic (value 180)
  writeSolidPng(glossPath, 2, 2, 200, 200, 200);
  writeSolidPng(metalPath, 4, 4, 180, 180, 180);

  const std::vector<TextureSet> sets = scanTextureSetsInFolder(dir);
  CHECK_EQ(sets.size(), size_t(1));
  CHECK(sets[0].roughnessIsGloss);

  const PreparedTextureSet prep = prepareTextureSet(sets[0]);
  CHECK(prep.packedMetallicRoughness);
  CHECK(prep.roughnessFactor.has_value());
  CHECK_NEAR(*prep.roughnessFactor, 1.0f, 1e-6f);
  CHECK(prep.metallicFactor.has_value());
  CHECK_NEAR(*prep.metallicFactor, 1.0f, 1e-6f);
  CHECK(fs::exists(prep.metallicRoughness));

  // Verify 4x4 dimensions and R=255, G=55 (255-200), B=180
  stbi_set_flip_vertically_on_load_thread(0);
  int w = 0, h = 0, comp = 0;
  unsigned char *px = stbi_load(prep.metallicRoughness.c_str(), &w, &h, &comp, 3);
  CHECK(px != nullptr);
  CHECK_EQ(w, 4);
  CHECK_EQ(h, 4);
  CHECK_EQ(int(px[0]), 255);
  CHECK_EQ(int(px[1]), 55);
  CHECK_EQ(int(px[2]), 180);
  stbi_image_free(px);

  // Second run reuses the file
  bool reused = false;
  const std::string second = packMetallicRoughness(glossPath, true, metalPath, prep.metallicRoughness, &reused);
  CHECK_EQ(second, prep.metallicRoughness);
  CHECK(reused);

  // Missing metallic: B=0, metallicFactor unset
  const std::string dir2 = testing::tempDir("texture_set_pack_rough_only");
  writeSolidPng(dir2 + "/wall_roughness.png", 2, 2, 120, 120, 120);
  const auto sets2 = scanTextureSetsInFolder(dir2);
  CHECK_EQ(sets2.size(), size_t(1));
  const PreparedTextureSet prep2 = prepareTextureSet(sets2[0]);
  CHECK(prep2.roughnessFactor.has_value());
  CHECK(!prep2.metallicFactor.has_value());
  px = stbi_load(prep2.metallicRoughness.c_str(), &w, &h, &comp, 3);
  CHECK(px != nullptr);
  CHECK_EQ(int(px[0]), 255);
  CHECK_EQ(int(px[1]), 120);
  CHECK_EQ(int(px[2]), 0);
  stbi_image_free(px);
}

TEST_CASE(texture_set_flips_directx_normals) {
  const std::string dir = testing::tempDir("texture_set_dx_normal");
  const std::string dxPath = dir + "/brick_nor_dx.png";
  writeSolidPng(dxPath, 2, 2, 128, 60, 255);

  const auto sets = scanTextureSetsInFolder(dir);
  CHECK_EQ(sets.size(), size_t(1));
  CHECK(sets[0].normalIsDirectX);

  const PreparedTextureSet prep = prepareTextureSet(sets[0]);
  CHECK(prep.flippedDirectXNormal);
  CHECK_EQ(fs::path(prep.normal).filename().string(), std::string("brick_nor_dx_gl.png"));
  CHECK(fs::exists(prep.normal));

  stbi_set_flip_vertically_on_load_thread(0);
  int w = 0, h = 0, comp = 0;
  unsigned char *px = stbi_load(prep.normal.c_str(), &w, &h, &comp, 3);
  CHECK(px != nullptr);
  CHECK_EQ(int(px[0]), 128);       // R unchanged
  CHECK_EQ(int(px[1]), 255 - 60);  // G inverted
  CHECK_EQ(int(px[2]), 255);       // B unchanged
  stbi_image_free(px);
}

TEST_CASE(texture_set_scan_skips_only_its_own_helper_files) {
  // A user's OpenGL normal map named "_gl" (no source beside it) is a real input
  const std::string dir = testing::tempDir("texture_set_user_gl");
  writeSolidPng(dir + "/wood_albedo.png", 2, 2, 200, 150, 100);
  writeSolidPng(dir + "/wood_normal_gl.png", 2, 2, 128, 128, 255);
  auto sets = scanTextureSetsInFolder(dir);
  CHECK_EQ(sets.size(), size_t(1));
  CHECK_EQ(fs::path(sets[0].normal).filename().string(), std::string("wood_normal_gl.png"));

  // The files written by preparing a set (flipped normal, packed roughness/metallic) are not read back as inputs
  const std::string dir2 = testing::tempDir("texture_set_helpers");
  writeSolidPng(dir2 + "/brick_albedo.png", 2, 2, 200, 150, 100);
  writeSolidPng(dir2 + "/brick_nor_dx.png", 2, 2, 128, 60, 255);
  writeSolidPng(dir2 + "/brick_roughness.png", 2, 2, 120, 120, 120);
  sets = scanTextureSetsInFolder(dir2);
  CHECK_EQ(sets.size(), size_t(1));
  const PreparedTextureSet prep = prepareTextureSet(sets[0]);
  CHECK(prep.flippedDirectXNormal);
  CHECK(prep.packedMetallicRoughness);
  sets = scanTextureSetsInFolder(dir2);
  CHECK_EQ(sets.size(), size_t(1));
  CHECK_EQ(fs::path(sets[0].normal).filename().string(), std::string("brick_nor_dx.png"));
  CHECK(sets[0].normalIsDirectX);
  CHECK_EQ(fs::path(sets[0].roughness).filename().string(), std::string("brick_roughness.png"));
}

TEST_CASE(texture_set_fills_a_material_file) {
  const std::string dir = testing::tempDir("texture_set_fill_mat");
  const std::string albedo = dir + "/slate_albedo.png";
  const std::string normalDx = dir + "/slate_NormalDX.png";
  const std::string rough = dir + "/slate_roughness.png";
  const std::string metal = dir + "/slate_metallic.png";
  const std::string ao = dir + "/slate_ao.png";
  writeSolidPng(albedo, 2, 2, 200, 180, 160);
  writeSolidPng(normalDx, 2, 2, 128, 100, 255);
  writeSolidPng(rough, 2, 2, 150, 150, 150);
  writeSolidPng(metal, 2, 2, 40, 40, 40);
  writeSolidPng(ao, 2, 2, 220, 220, 220);

  std::string status;
  const std::string matPath = createMaterialFromTextureSet(resourcesOf(engine), albedo, &status);
  CHECK(!matPath.empty());
  CHECK(fs::exists(matPath));

  // Load the written material file onto an entity, reload it, and verify all slots and factors
  GameEntity box = engine.create("Box", Desc("box"));
  CHECK(box.setMaterial(matPath));
  CHECK(resourcesOf(engine).reloadMaterialFile(matPath));

  const Material &m = materialOf(engine, box);
  CHECK(m.hasDiffuseTexture());
  CHECK(!Material::isDefaultTexture(m.getNormal()) && m.getNormal() != 0);
  CHECK(!Material::isDefaultTexture(m.getMetallicRoughness()));
  CHECK(!Material::isDefaultTexture(m.getOcclusion()));
  CHECK_NEAR(m.getRoughness(), 1.0f, 1e-6f);
  CHECK_NEAR(m.getMetallic(), 1.0f, 1e-6f);
}

TEST_CASE(texture_set_fill_clears_the_slots_the_set_has_not) {
  const std::string dir = testing::tempDir("texture_set_clear_slots");
  writeSolidPng(dir + "/old_normal.png", 2, 2, 128, 128, 255);
  writeSolidPng(dir + "/stone_albedo.png", 2, 2, 90, 90, 90);
  GameEntity entity = engine.create("Filled", Desc("box"));
  resourcesOf(engine).setTexture(entity.id(), 0, TextureSlot::Normal, dir + "/old_normal.png");
  const GLuint defaultNormal = resourcesOf(engine).getMaterial(0).getNormal();
  CHECK(materialOf(engine, entity).getNormal() != defaultNormal);

  const auto sets = scanTextureSetsInFolder(dir);
  const TextureSet *stone = nullptr;
  for (const TextureSet &set : sets)
    if (set.name == "stone")
      stone = &set;
  CHECK(stone != nullptr);
  applyPreparedTextureSet(resourcesOf(engine), entity.id(), 0, prepareTextureSet(*stone));
  CHECK(materialOf(engine, entity).getNormal() == defaultNormal);
  CHECK(materialOf(engine, entity).hasDiffuseTexture());
}

TEST_CASE(texture_from_outside_the_project_is_copied_into_assets) {
  const std::string dir = testing::tempDir("texture_outside");
  const std::string outside = dir + "/bark_albedo.png";
  writeSolidPng(outside, 2, 2, 120, 80, 40);
  const std::string sub = "test_copy_" + fs::path(dir).filename().string();
  const fs::path folder = EngineConfig::resolveAsset("textures/" + MaterialFile::safeName(sub));

  const std::string copied = copyTextureIntoAssets(outside, sub);
  CHECK(copied != outside);
  CHECK(fs::exists(copied));
  CHECK(!fs::path(MaterialFile::assetRelativePath(copied)).is_absolute());
  // The same file again reuses the copy; a different one with the same name gets a free name
  CHECK_EQ(copyTextureIntoAssets(outside, sub), copied);
  writeSolidPng(outside, 2, 2, 10, 200, 10);
  const std::string second = copyTextureIntoAssets(outside, sub);
  CHECK(second != copied);
  CHECK(fs::exists(second));
  CHECK_EQ(copyTextureIntoAssets(outside, sub), second); // the numbered copy is reused, not copied again
  // A path already inside the asset folders is used where it is
  CHECK_EQ(copyTextureIntoAssets(copied, sub), copied);
  std::error_code ec;
  fs::remove_all(folder, ec);
}

TEST_CASE(texture_set_fill_resets_factors_of_a_cleared_metallic_map) {
  const std::string dir = testing::tempDir("texture_set_reset_factors");
  writeSolidPng(dir + "/iron_albedo.png", 2, 2, 150, 150, 150);
  writeSolidPng(dir + "/iron_metallic.png", 2, 2, 255, 255, 255);
  writeSolidPng(dir + "/iron_roughness.png", 2, 2, 60, 60, 60);
  writeSolidPng(dir + "/cloth_albedo.png", 2, 2, 200, 30, 30);
  GameEntity metal = engine.create("Metal", Desc("box"));
  GameEntity tuned = engine.create("Tuned", Desc("box"));
  const auto sets = scanTextureSetsInFolder(dir);
  auto setNamed = [&](const char *name) {
    for (const TextureSet &set : sets)
      if (set.name == name)
        return set;
    CHECK(false);
    return TextureSet{};
  };

  // Iron packs a metallic map with factors 1; cloth after it clears the map and its factors
  applyPreparedTextureSet(resourcesOf(engine), metal.id(), 0, prepareTextureSet(setNamed("iron")));
  CHECK_NEAR(materialOf(engine, metal).getMetallic(), 1.0f, 1e-6f);
  applyPreparedTextureSet(resourcesOf(engine), metal.id(), 0, prepareTextureSet(setNamed("cloth")));
  CHECK(Material::isDefaultTexture(materialOf(engine, metal).getMetallicRoughness()));
  CHECK_NEAR(materialOf(engine, metal).getMetallic(), 0.0f, 1e-6f);
  CHECK_NEAR(materialOf(engine, metal).getRoughness(), 0.5f, 1e-6f);

  // A part without a metallic map keeps the values set by hand
  resourcesOf(engine).setMetallic(tuned.id(), 0, 0.3f);
  resourcesOf(engine).setRoughness(tuned.id(), 0, 0.8f);
  applyPreparedTextureSet(resourcesOf(engine), tuned.id(), 0, prepareTextureSet(setNamed("cloth")));
  CHECK_NEAR(materialOf(engine, tuned).getMetallic(), 0.3f, 1e-6f);
  CHECK_NEAR(materialOf(engine, tuned).getRoughness(), 0.8f, 1e-6f);
}
