// Phase 4 tests: extracting a model's materials and embedded textures into files, the `.import.json` link file,
// switching loaded instances, re-running Extract without overwriting, name-fallback matching, and OBJ external
// textures.

#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/material.h"
#include "rendering/resources/meshGlbImages.h"
#include "rendering/resources/modelImport.h"
#include "systems/render/modelExtract.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <tiny_gltf_loader/tiny_gltf_v3.h>

namespace fs = std::filesystem;

namespace {
void writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}

std::vector<uint8_t> readBytes(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

uint32_t handleOf(Engine &engine, const GameEntity &entity, size_t part = 0) {
  return engine.get<Model>(entity.id()).materialHandles.at(part);
}

const Material &materialOf(Engine &engine, const GameEntity &entity, size_t part = 0) {
  return resourcesOf(engine).getMaterial(handleOf(engine, entity, part));
}

std::string copyPineGlb(const std::string &tempName) {
  const std::string dir = testing::tempDir(tempName);
  const std::string src = EngineConfig::resolvePath("../examples/assets/models/tree/pine.glb");
  const std::string dst = dir + "/pine.glb";
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing);
  return dst;
}

std::string twoPartObj(const std::string &tempName, const std::string &texFile = {}) {
  const std::string dir = testing::tempDir(tempName);
  std::string mtl = "newmtl red\nKd 1 0 0\n";
  if (!texFile.empty())
    mtl += "map_Kd " + texFile + "\n";
  mtl += "newmtl blue\nKd 0 0 1\n";
  writeFile(dir + "/two.mtl", mtl);
  writeFile(dir + "/two.obj", "mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\nvn 0 0 1\n"
                              "o first\nusemtl red\nf 1//1 2//1 3//1\no second\nusemtl blue\nf 4//1 5//1 6//1\n");
  return dir + "/two.obj";
}

std::set<std::string> filesIn(const fs::path &folder) {
  std::set<std::string> names;
  if (fs::exists(folder))
    for (const auto &entry : fs::directory_iterator(folder))
      names.insert(entry.path().filename().string());
  return names;
}
} // namespace

TEST_CASE(extract_writes_embedded_textures_and_materials) {
  const std::string glb = copyPineGlb("extract_glb");
  const fs::path dir = fs::path(glb).parent_path();

  const ExtractResult res = extractModel(resourcesOf(engine), glb);
  CHECK_EQ(res.materialsWritten, 2);
  CHECK_EQ(res.materialsKept, 0);
  CHECK_EQ(res.texturesWritten, 2);
  CHECK_EQ(res.texturesKept, 0);
  CHECK(res.warnings.empty());
  CHECK(fs::exists(glb + ".import.json"));

  // Check raw embedded image bytes match the written files byte-for-byte
  const std::vector<uint8_t> rawGlb = readBytes(glb);
  tinygltf3::Model parsed;
  tinygltf3::ErrorStack errors;
  tg3_parse_options opts;
  tg3_parse_options_init(&opts);
  CHECK(tg3_parse_auto(parsed.get(), errors.get(), rawGlb.data(), static_cast<uint64_t>(rawGlb.size()),
                       dir.string().c_str(), static_cast<uint32_t>(dir.string().size()), &opts) == TG3_OK);

  std::vector<std::vector<uint8_t>> expectedImages;
  for (uint32_t i = 0; i < parsed.get()->images_count; ++i)
    expectedImages.push_back(gltfImages::extractImageBytes(*parsed.get(), parsed.get()->images[i]));

  int matchedImages = 0;
  for (const auto &entry : fs::directory_iterator(dir / "pine_textures")) {
    const std::vector<uint8_t> written = readBytes(entry.path().string());
    for (const auto &expected : expectedImages) {
      if (written == expected) {
        ++matchedImages;
        break;
      }
    }
  }
  CHECK_EQ(matchedImages, 2);

  // Every material file in pine_materials is readable and carries the source factors
  const auto entries = readModelImport(glb);
  CHECK_EQ(entries.size(), size_t(2));
  for (const auto &entry : entries) {
    CHECK(fs::exists(entry.file));
    const auto handle = resourcesOf(engine).loadMaterialFile(entry.file);
    CHECK(handle.has_value());
  }
}

TEST_CASE(extract_applies_to_loaded_and_new_instances) {
  const std::string glb = copyPineGlb("extract_apply");
  GameEntity unchanged = engine.create("Unchanged", Desc(glb).at(0, 0, 0));
  GameEntity changed = engine.create("Changed", Desc(glb).at(5, 0, 0));
  changed.setRoughness(0.12f, 0);

  const ExtractResult res = extractModel(resourcesOf(engine), glb);
  CHECK_EQ(res.materialsWritten, 2);
  resourcesOf(engine).applyModelImport(glb);

  const auto entries = readModelImport(glb);
  CHECK_EQ(entries.size(), size_t(2));
  const std::string file0 = ResourceSystem::canonicalMaterialPath(entries[0].file);

  // Unchanged instance switched to the file's shared material; changed part kept its own roughness
  CHECK_EQ(unchanged.material(0), file0);
  CHECK_EQ(resourcesOf(engine).materialFilePath(handleOf(engine, unchanged, 0)), file0);
  CHECK_NEAR(materialOf(engine, changed, 0).getRoughness(), 0.12f, 1e-6f);
  CHECK(handleOf(engine, changed, 0) != handleOf(engine, unchanged, 0));

  // A third instance created after Extract uses the linked material file directly
  GameEntity fresh = engine.create("Fresh", Desc(glb).at(10, 0, 0));
  CHECK_EQ(handleOf(engine, fresh, 0), handleOf(engine, unchanged, 0));
  CHECK_EQ(fresh.material(0), file0);

  // Save scene: unchanged and fresh write no "material" override for part 0 (it is now the model's own)
  const std::string scene = testing::tempDir("extract_scene") + "/scene.json";
  CHECK(testing::saveWholeScene(engine, scene));
  {
    std::ifstream in(scene);
    const nlohmann::json data = nlohmann::json::parse(in);
    for (const nlohmann::json &entity : data["entities"]) {
      if (!entity.contains("components") || !entity["components"].contains("Model"))
        continue;
      const std::string name = entity.value("name", std::string());
      const nlohmann::json parts = entity["components"]["Model"].value("parts", nlohmann::json::array());
      if (name == "Unchanged" || name == "Fresh")
        CHECK(parts.empty());
      else if (name == "Changed")
        CHECK(!parts.empty());
    }
  }

  // Reload scene: all three keep their state
  unchanged.destroy();
  changed.destroy();
  fresh.destroy();
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine, file0]() {
    GameEntity u = engine.find("Unchanged");
    GameEntity c = engine.find("Changed");
    GameEntity f = engine.find("Fresh");
    CHECK(u.valid() && c.valid() && f.valid());
    CHECK_EQ(u.material(0), file0);
    CHECK_EQ(f.material(0), file0);
    CHECK_EQ(handleOf(engine, u, 0), handleOf(engine, f, 0));
    CHECK_NEAR(materialOf(engine, c, 0).getRoughness(), 0.12f, 1e-6f);
  });
}

TEST_CASE(extract_again_keeps_edited_files) {
  const std::string glb = copyPineGlb("extract_again");
  const fs::path dir = fs::path(glb).parent_path();

  CHECK(setModelAnimation(glb, "models/pack.glb", true));
  const ExtractResult first = extractModel(resourcesOf(engine), glb);
  CHECK_EQ(first.materialsWritten, 2);
  CHECK_EQ(first.texturesWritten, 2);
  CHECK_EQ(readModelAnimations(glb).size(), size_t(1)); // what else the import file holds stays

  // Hand-edit the first material file and delete one extracted texture
  const auto entries = readModelImport(glb);
  CHECK(!entries.empty());
  const std::string editedPath = entries[0].file;
  const std::string customContent = "{\"format\":\"keep-material\",\"version\":1,\"roughness\":0.99}\n";
  writeFile(editedPath, customContent);

  std::string deletedTex;
  for (const auto &entry : fs::directory_iterator(dir / "pine_textures")) {
    deletedTex = entry.path().string();
    fs::remove(entry.path());
    break;
  }
  CHECK(!deletedTex.empty());

  const ExtractResult second = extractModel(resourcesOf(engine), glb);
  CHECK_EQ(second.materialsWritten, 0);
  CHECK_EQ(second.materialsKept, 2);
  CHECK_EQ(second.texturesWritten, 1);
  CHECK_EQ(second.texturesKept, 1);

  // Hand-edited material file is untouched; deleted texture is back
  std::ifstream in(editedPath);
  const std::string after((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK_EQ(after, customContent);
  CHECK(fs::exists(deletedTex));
}

TEST_CASE(model_import_matches_by_name_when_the_index_moved) {
  const std::string obj = twoPartObj("extract_reorder");
  const fs::path dir = fs::path(obj).parent_path();

  // Write a material file and a link file where index 0 names "blue" (which is actually index 1) and index 1 names
  // "missing" (no match)
  const std::string customMat = PathUtils::normalizeSeparators((dir / "custom_blue.mat.json").string());
  writeFile(customMat, R"({"format":"keep-material","version":1,"roughness":0.17})");
  writeFile(obj + ".import.json", std::string(R"({"format":"keep-model-import","version":1,"materials":[)") +
                                      R"({"index":0,"name":"blue","file":")" + customMat + R"("},)" +
                                      R"({"index":1,"name":"missing","file":")" + customMat + R"("}]})");

  GameEntity entity = engine.create("Reordered", Desc(obj));
  // Part 0 ("red") was not matched -> keeps original red diffuse color and no source file
  CHECK_EQ(entity.material(0), std::string());
  CHECK_NEAR(materialOf(engine, entity, 0).getDiffuseColor(), glm::vec3(1, 0, 0), 1e-6f);
  // Part 1 ("blue") matched by name despite index 0 -> uses custom_blue.mat.json
  CHECK_EQ(entity.material(1), ResourceSystem::canonicalMaterialPath(customMat));
  CHECK_NEAR(materialOf(engine, entity, 1).getRoughness(), 0.17f, 1e-6f);
}

TEST_CASE(extract_after_a_reorder_does_not_link_a_material_twice) {
  const std::string obj = twoPartObj("extract_reorder_again");
  const fs::path dir = fs::path(obj).parent_path();
  // "blue" is linked by name at the index it had before the model was re-exported
  const std::string customMat = PathUtils::normalizeSeparators((dir / "custom_blue.mat.json").string());
  writeFile(customMat, R"({"format":"keep-material","version":1,"roughness":0.17})");
  writeFile(obj + ".import.json", std::string(R"({"format":"keep-model-import","version":1,"materials":[)") +
                                      R"({"index":0,"name":"blue","file":")" + customMat + R"("}]})");

  extractModel(resourcesOf(engine), obj);
  const auto entries = readModelImport(obj);
  int blue = 0, red = 0;
  for (const auto &entry : entries) {
    blue += entry.name == "blue" ? 1 : 0;
    red += entry.name == "red" ? 1 : 0;
  }
  CHECK_EQ(blue, 1);
  CHECK_EQ(red, 1);
  GameEntity entity = engine.create("Reordered again", Desc(obj));
  CHECK_NEAR(materialOf(engine, entity, 1).getRoughness(), 0.17f, 1e-6f);
}

TEST_CASE(extract_obj_with_external_texture) {
  // Copy a small existing PNG next to the OBJ so map_Kd resolves
  const std::string dir = testing::tempDir("extract_obj_tex");
  const std::string texSrc = EngineConfig::resolvePath("../tests/fixtures/pbr/orm.png");
  const std::string texDst = dir + "/albedo.png";
  fs::copy_file(texSrc, texDst, fs::copy_options::overwrite_existing);

  writeFile(dir + "/two.mtl", "newmtl red\nKd 1 0 0\nmap_Kd albedo.png\nnewmtl blue\nKd 0 0 1\n");
  writeFile(dir + "/two.obj", "mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\nvn 0 0 1\n"
                              "o first\nusemtl red\nf 1//1 2//1 3//1\no second\nusemtl blue\nf 4//1 5//1 6//1\n");
  const std::string obj = dir + "/two.obj";

  const ExtractResult res = extractModel(resourcesOf(engine), obj);
  CHECK_EQ(res.materialsWritten, 2);
  CHECK_EQ(res.texturesWritten, 0);
  CHECK_EQ(res.texturesKept, 0);
  CHECK(!fs::exists(dir + "/two_textures"));

  // The red material points at the existing albedo.png
  std::ifstream in(dir + "/two_materials/red.mat.json");
  const nlohmann::json data = nlohmann::json::parse(in);
  CHECK(data.contains("textures") && data["textures"].contains("diffuse"));
  CHECK_EQ(fs::path(data["textures"]["diffuse"].get<std::string>()).filename().string(), std::string("albedo.png"));
}

TEST_CASE(extract_one_material_leaves_the_others_in_the_model) {
  ResourceSystem &resources = resourcesOf(engine);
  const std::string whole = copyPineGlb("extract_whole"), glb = copyPineGlb("extract_one");
  const fs::path wholeDir = fs::path(whole).parent_path(), dir = fs::path(glb).parent_path();
  CHECK_EQ(extractModel(resources, whole).materialsWritten, 2);

  GameEntity tree = engine.create("Tree", Desc(glb));
  const std::vector<SourceMaterial> materials = sourceMaterials(resources, glb);
  CHECK_EQ(materials.size(), size_t(2));
  const SourceMaterial second = materials.at(1);
  CHECK_EQ(second.name, resources.getMesh(engine.get<Model>(tree.id()).meshHandle).getMtlMaterials()[1].name);

  const std::string file = extractMaterial(resources, glb, second.index);
  CHECK(fs::exists(file));
  CHECK_EQ(filesIn(dir / "pine_materials").size(), size_t(1));
  CHECK_EQ(filesIn(dir / "pine_textures").size(), size_t(1));
  // Named as Extract names it when it takes them all
  CHECK_EQ(filesIn(wholeDir / "pine_materials").count(fs::path(file).filename().string()), size_t(1));
  CHECK_EQ(filesIn(wholeDir / "pine_textures").count(*filesIn(dir / "pine_textures").begin()), size_t(1));

  // The model's instances use the file, with its texture, on that material's part alone
  CHECK_EQ(readModelImport(glb).size(), size_t(1));
  const std::string canonical = ResourceSystem::canonicalMaterialPath(file);
  int linked = 0;
  for (size_t part = 0; part < engine.get<Model>(tree.id()).materialHandles.size(); ++part)
    if (tree.material(static_cast<int>(part)) == canonical) {
      ++linked;
      CHECK(materialOf(engine, tree, part).hasDiffuseTexture());
      CHECK(!resources.getTexturePath(materialOf(engine, tree, part).getDiffuse()).empty());
    }
  CHECK_EQ(linked, 1);

  // Asked again it is the same file; taking the rest out later keeps it
  CHECK_EQ(ResourceSystem::canonicalMaterialPath(extractMaterial(resources, glb, second.index)), canonical);
  CHECK_EQ(filesIn(dir / "pine_materials").size(), size_t(1));
  const ExtractResult rest = extractModel(resources, glb);
  CHECK_EQ(rest.materialsWritten, 1);
  CHECK_EQ(rest.materialsKept, 1);
  CHECK_EQ(rest.texturesWritten, 1);
  CHECK_EQ(filesIn(dir / "pine_materials") == filesIn(wholeDir / "pine_materials"), true);
  CHECK_EQ(filesIn(dir / "pine_textures") == filesIn(wholeDir / "pine_textures"), true);

  CHECK_EQ(extractMaterial(resources, glb, 7), std::string()); // no such material
  CHECK_EQ(extractMaterial(resources, glb + "x", 0), std::string());
}

// A link to a file that is gone gets the new one in its place; one to a file that is there is what the material is
TEST_CASE(extract_one_material_follows_or_mends_its_link) {
  ResourceSystem &resources = resourcesOf(engine);
  const std::string obj = twoPartObj("extract_one_link");
  const fs::path dir = fs::path(obj).parent_path();
  const std::string own = PathUtils::normalizeSeparators((dir / "own.mat.json").string());
  const std::string gone = PathUtils::normalizeSeparators((dir / "gone.mat.json").string());
  writeFile(own, R"({"format":"keep-material","version":1,"roughness":0.17})");
  writeFile(obj + ".import.json", std::string(R"({"format":"keep-model-import","version":1,"materials":[)") +
                                      R"({"index":0,"name":"red","file":")" + own + R"("},)" +
                                      R"({"index":1,"name":"blue","file":")" + gone + R"("}]})");
  CHECK_EQ(extractMaterial(resources, obj, 0), own);
  CHECK(!fs::exists(dir / "two_materials"));

  const std::string blue = extractMaterial(resources, obj, 1);
  CHECK_EQ(fs::path(blue).filename().string(), std::string("blue.mat.json"));
  const auto links = readModelImport(obj);
  CHECK_EQ(links.size(), size_t(2));
  CHECK_EQ(links[0].file, own);
  CHECK_EQ(links[1].file, blue);
}

// Deleted while the engine has it loaded, a material's file is written again, with the model's values
TEST_CASE(extract_one_material_whose_loaded_file_was_deleted) {
  ResourceSystem &resources = resourcesOf(engine);
  const std::string obj = twoPartObj("extract_one_deleted");
  const std::string file = extractMaterial(resources, obj, 0);
  GameEntity entity = engine.create("Two", Desc(obj));
  resources.getMaterial(handleOf(engine, entity)).setRoughness(0.9f); // the file's shared material, not saved
  CHECK(fs::remove(file));
  CHECK_EQ(extractMaterial(resources, obj, 0), file);
  CHECK(fs::exists(file));
  CHECK(std::abs(materialOf(engine, entity).getRoughness() - 0.9f) > 0.01f);

  // Taking them all out does the same
  resources.getMaterial(handleOf(engine, entity)).setRoughness(0.9f);
  CHECK(fs::remove(file));
  CHECK_EQ(extractModel(resources, obj).materialsWritten, 2);
  resources.applyModelImport(obj);
  CHECK(std::abs(materialOf(engine, entity).getRoughness() - 0.9f) > 0.01f);
}

// A texture that cannot be written: no material file without it, no link, and the model as it was
TEST_CASE(extract_stops_at_a_texture_it_cannot_write) {
  ResourceSystem &resources = resourcesOf(engine);
  const std::string glb = copyPineGlb("extract_blocked");
  const fs::path dir = fs::path(glb).parent_path();
  writeFile((dir / "pine_textures").string(), "a file where the folder would go");
  GameEntity tree = engine.create("Tree", Desc(glb));
  const uint32_t before = handleOf(engine, tree);

  CHECK_EQ(extractMaterial(resources, glb, 0), std::string());
  const ExtractResult all = extractModel(resources, glb);
  resources.applyModelImport(glb);
  CHECK_EQ(all.materialsWritten, 0);
  CHECK(!all.warnings.empty());
  CHECK(filesIn(dir / "pine_materials").empty());
  CHECK(readModelImport(glb).empty());
  CHECK_EQ(handleOf(engine, tree), before);
}
