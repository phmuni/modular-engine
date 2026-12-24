// Phase 3 material tests: submesh picking, Create > Material defaults and naming, Save as material file, and
// Game-view material drop (single part vs Shift/all parts).

#include "components/camera.h"
#include "components/model.h"
#include "describe.h"
#include "editor/assetBrowser.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/material.h"
#include "systems/app/windowSystem.h"
#include "systems/render/materialFile.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
const char *const kRedMetal = "../tests/fixtures/materials/red_metal.mat.json";
const char *const kDissolve = "shaders/examples/dissolve.glsl";

void writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

uint32_t handleOf(Engine &engine, const GameEntity &entity, size_t part = 0) {
  return engine.get<Model>(entity.id()).materialHandles.at(part);
}

const Material &materialOf(Engine &engine, const GameEntity &entity, size_t part = 0) {
  return resourcesOf(engine).getMaterial(handleOf(engine, entity, part));
}

// Two triangles in the z=0 plane: part 0 in [0,1]x[0,1], part 1 in [2,3]x[0,1]
std::string twoPartModel(const std::string &name) {
  const std::string dir = testing::tempDir(name);
  writeFile(dir + "/two.mtl", "newmtl red\nKd 1 0 0\nnewmtl blue\nKd 0 0 1\n");
  writeFile(dir + "/two.obj", "mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\nvn 0 0 1\n"
                              "o first\nusemtl red\nf 1//1 2//1 3//1\no second\nusemtl blue\nf 4//1 5//1 6//1\n");
  return dir + "/two.obj";
}
// A model with its textures inside it, copied where files can be written beside it
std::string pineModel(const std::string &name) {
  const std::string to = testing::tempDir(name) + "/pine.glb";
  std::filesystem::copy_file(EngineConfig::resolvePath("../examples/assets/models/tree/pine.glb"), to,
                             std::filesystem::copy_options::overwrite_existing);
  return to;
}
} // namespace

TEST_CASE(model_raycast_reports_the_part_hit) {
  const std::string model = twoPartModel("raycast_submesh");
  GameEntity entity = engine.create("Two", Desc(model).at(0, 0, 0));

  const auto hit0 = engine.physics().raycastModels(glm::vec3(0.25f, 0.25f, 2.0f), glm::vec3(0.0f, 0.0f, -1.0f));
  CHECK(hit0.has_value());
  CHECK_EQ(hit0->entity, entity.id());
  CHECK_EQ(hit0->submesh, 0);

  const auto hit1 = engine.physics().raycastModels(glm::vec3(2.25f, 0.25f, 2.0f), glm::vec3(0.0f, 0.0f, -1.0f));
  CHECK(hit1.has_value());
  CHECK_EQ(hit1->entity, entity.id());
  CHECK_EQ(hit1->submesh, 1);

  // Engine::pickModel carries the submesh through screenRay -> raycastModels
  engine.camera().lookAt({2.25f, 0.25f, 3.0f}, {2.25f, 0.25f, 0.0f});
  steps.step(1, [&engine, entity]() {
    int w = 0, h = 0;
    SDL_GetWindowSize(engine.getSystemManager().getSystem<WindowSystem>().getWindow(), &w, &h);
    const auto picked = engine.pickModel(glm::vec2(w * 0.5f, h * 0.5f));
    CHECK(picked.has_value());
    CHECK_EQ(picked->entity, entity.id());
    CHECK_EQ(picked->submesh, 1);
  });
}

TEST_CASE(material_file_created_with_defaults) {
  const std::string dir = testing::tempDir("material_create");
  const std::string first = MaterialFile::createMaterialFile(dir, "Wood");
  CHECK(!first.empty());
  CHECK(std::filesystem::exists(first));
  CHECK_EQ(std::filesystem::path(first).filename().string(), std::string("Wood.mat.json"));

  // Readable by the engine with expected defaults
  GameEntity box = engine.create("Box", Desc("box"));
  CHECK(box.setMaterial(first));
  const Material &m = materialOf(engine, box);
  CHECK_NEAR(m.getDiffuseColor(), glm::vec3(0.8f), 1e-5f);
  CHECK_NEAR(m.getRoughness(), 0.5f, 1e-6f);
  CHECK_NEAR(m.getMetallic(), 0.0f, 1e-6f);
  CHECK(m.getBaseAlphaMode() == AlphaMode::Opaque);

  // Second call with the same name gets " 2", third gets " 3"
  const std::string second = MaterialFile::createMaterialFile(dir, "Wood");
  CHECK_EQ(std::filesystem::path(second).filename().string(), std::string("Wood 2.mat.json"));
  const std::string third = MaterialFile::createMaterialFile(dir, "Wood");
  CHECK_EQ(std::filesystem::path(third).filename().string(), std::string("Wood 3.mat.json"));

  // Unsafe characters become '_'
  const std::string safe = MaterialFile::createMaterialFile(dir, "A/B:C*D");
  CHECK_EQ(std::filesystem::path(safe).filename().string(), std::string("A_B_C_D.mat.json"));
}

TEST_CASE(material_save_as_from_a_part) {
  const std::string dir = testing::tempDir("material_save_as");
  const std::string model = twoPartModel("material_save_as_model");
  GameEntity a = engine.create("A", Desc(model).at(0, 0, 0));
  a.setRoughness(0.3f, 0);
  a.setShader(kDissolve, 0);

  const std::string saved = EditorUISystem::savePartAsMaterialFile(engine, a.id(), 0, "CustomPart", dir);
  CHECK(!saved.empty());
  CHECK(std::filesystem::exists(saved));

  // Part 0 now shares the saved file
  const std::string canonical = ResourceSystem::canonicalMaterialPath(saved);
  CHECK_EQ(a.material(0), canonical);
  CHECK_EQ(resourcesOf(engine).materialFilePath(handleOf(engine, a, 0)), canonical);
  CHECK_EQ(a.material(1), std::string());

  // Another entity given the file has the same values
  GameEntity b = engine.create("B", Desc("box").at(3, 0, 0));
  CHECK(b.setMaterial(saved));
  CHECK_EQ(handleOf(engine, b, 0), handleOf(engine, a, 0));
  CHECK_NEAR(materialOf(engine, b).getRoughness(), 0.3f, 1e-6f);
  CHECK_EQ(materialOf(engine, b).getShaderPath(), std::string(kDissolve));
}

TEST_CASE(material_drop_applies_to_part_or_all_parts) {
  const std::string model = twoPartModel("material_drop");
  GameEntity a = engine.create("A", Desc(model).at(0, 0, 0));
  const std::string canonical = ResourceSystem::canonicalMaterialPath(kRedMetal);

  // Drop on part 1 only
  MaterialFiles &materials = engine.getSystemManager().getSystem<EditorUISystem>().materials();
  CHECK(materials.assign(engine, a.id(), 1, kRedMetal));
  CHECK_EQ(a.material(0), std::string());
  CHECK_EQ(a.material(1), canonical);

  // Shift+drop applies to every part
  CHECK(materials.assign(engine, a.id(), -1, kRedMetal));
  CHECK_EQ(a.material(0), canonical);
  CHECK_EQ(a.material(1), canonical);

  // Dropping on an invalid entity fails cleanly
  CHECK(!materials.assign(engine, -1, 0, kRedMetal));
}

// A material dragged out of a model, onto something else: it gets a file, which both use from then on
TEST_CASE(material_drop_from_inside_a_model) {
  const std::string pine = pineModel("material_drop_inside");
  GameEntity tree = engine.create("Tree", Desc(pine).at(0, 0, 0));
  GameEntity box = engine.create("Box", Desc("box").at(5, 0, 0));
  steps.step(1, [&engine, pine, tree, box]() mutable {
    MaterialFiles &materials = engine.getSystemManager().getSystem<EditorUISystem>().materials();
    CHECK(materials.assign(engine, box.id(), 0, AssetBrowser::modelMaterialPath(pine, 0)));
    const std::string file = box.material(0);
    CHECK(!file.empty());
    CHECK(std::filesystem::exists(EngineConfig::resolveAsset(file)));
    CHECK(materialOf(engine, box).hasDiffuseTexture());
    CHECK_EQ(tree.material(0), file);
    CHECK_EQ(handleOf(engine, box), handleOf(engine, tree));
    // One that is not there changes nothing
    CHECK(!materials.assign(engine, box.id(), 0, AssetBrowser::modelMaterialPath(pine, 9)));
    CHECK_EQ(box.material(0), file);
    engine.editing().undo();
  });
  // Undone, the box has its own material again, and the tree still looks the same
  steps.step(2, [&engine]() {
    GameEntity tree = engine.find("Tree"), box = engine.find("Box");
    CHECK(tree.valid() && box.valid());
    CHECK_EQ(box.material(0), std::string());
    CHECK(!tree.material(0).empty());
    CHECK(materialOf(engine, tree).hasDiffuseTexture());
  });
}

// Save as material file on a part whose textures are inside the model: they become files, and the material names them
TEST_CASE(material_save_as_takes_the_textures_out_of_the_model) {
  const std::string pine = pineModel("material_save_inside");
  const std::filesystem::path dir = std::filesystem::path(pine).parent_path();
  GameEntity tree = engine.create("Tree", Desc(pine).at(0, 0, 0));
  tree.setRoughness(0.21f, 0);
  const gpu::Texture inside = materialOf(engine, tree).getDiffuse();
  CHECK(resourcesOf(engine).getTexturePath(inside).empty());

  const std::string saved =
      EditorUISystem::savePartAsMaterialFile(engine, tree.id(), 0, "Bark", (dir / "saved").string());
  CHECK(!saved.empty());
  std::ifstream in(saved);
  const nlohmann::json data = nlohmann::json::parse(in);
  CHECK(data.contains("textures") && data["textures"].contains("diffuse"));
  CHECK(std::filesystem::exists(data["textures"]["diffuse"].get<std::string>()));
  CHECK_NEAR(data["roughness"].get<float>(), 0.21f, 1e-6f);
  CHECK_EQ(tree.material(0), ResourceSystem::canonicalMaterialPath(saved));
  CHECK(materialOf(engine, tree).hasDiffuseTexture());
  CHECK(!resourcesOf(engine).getTexturePath(materialOf(engine, tree).getDiffuse()).empty());
  // Only this part has the file: the model is not linked to it
  CHECK(!std::filesystem::exists(pine + ".import.json"));
}

// The textures cannot be written: nothing is saved, and the part and the undo steps stay as they were
TEST_CASE(material_save_as_stops_at_a_texture_it_cannot_write) {
  const std::string pine = pineModel("material_save_blocked");
  const std::filesystem::path dir = std::filesystem::path(pine).parent_path();
  writeFile((dir / "pine_textures").string(), "a file where the folder would go");
  GameEntity tree = engine.create("Tree", Desc(pine).at(0, 0, 0));
  const uint32_t before = handleOf(engine, tree);
  const auto steps0 = engine.editing().undoSequence();
  CHECK_EQ(EditorUISystem::savePartAsMaterialFile(engine, tree.id(), 0, "Bark", (dir / "saved").string()),
           std::string());
  CHECK(!std::filesystem::exists(dir / "saved"));
  CHECK_EQ(handleOf(engine, tree), before);
  CHECK_EQ(engine.editing().undoSequence(), steps0);
}
