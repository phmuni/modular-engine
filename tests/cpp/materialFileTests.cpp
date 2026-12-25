// Material files (assets/materials/*.mat.json): one shared material for every part that names the file, a copy for the
// part an entity changes afterwards, the file's values, writing a material back as a file, and scenes keeping the
// link to the file and only what an entity changed on top of it.

#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/material.h"
#include "systems/render/materialFile.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
const char *const kRedMetal = "../tests/fixtures/materials/red_metal.mat.json";
const char *const kOrm = "../tests/fixtures/pbr/orm.png";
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

// A model file of two parts (two materials), since the engine's own models have one
std::string twoPartModel(const std::string &name) {
  const std::string dir = testing::tempDir(name);
  writeFile(dir + "/two.mtl", "newmtl red\nKd 1 0 0\nnewmtl blue\nKd 0 0 1\n");
  writeFile(dir + "/two.obj", "mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\nvn 0 0 1\n"
                              "o first\nusemtl red\nf 1//1 2//1 3//1\no second\nusemtl blue\nf 4//1 5//1 6//1\n");
  return dir + "/two.obj";
}
} // namespace

TEST_CASE(material_file_is_shared_until_an_entity_changes_its_part) {
  const std::string model = twoPartModel("material_shared");
  GameEntity a = engine.create("A", Desc(model).at(0, 0, 0));
  GameEntity b = engine.create("B", Desc(model).at(3, 0, 0));
  const uint32_t ownA1 = handleOf(engine, a, 1);
  CHECK_EQ(a.material(), std::string());

  CHECK(a.setMaterial(kRedMetal, 0));
  CHECK(b.setMaterial(kRedMetal)); // every part
  const std::string canonical = ResourceSystem::canonicalMaterialPath(kRedMetal);
  CHECK_EQ(a.material(0), canonical);
  CHECK_EQ(a.material(1), std::string()); // only the part that got it
  CHECK_EQ(handleOf(engine, a, 1), ownA1);
  CHECK_EQ(b.material(1), canonical);
  // One material for all of them, with the file's values
  const uint32_t shared = handleOf(engine, a, 0);
  CHECK_EQ(handleOf(engine, b, 0), shared);
  CHECK_EQ(handleOf(engine, b, 1), shared);
  CHECK_EQ(resourcesOf(engine).materialFilePath(shared), canonical);
  CHECK_NEAR(materialOf(engine, a).getMetallic(), 0.75f, 1e-6f);
  CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.25f, 1e-6f);
  CHECK_NEAR(materialOf(engine, a).getDiffuseColor(), glm::vec3(1, 0, 0), 1e-6f);

  // Changing A's part gives A a copy; B keeps the shared one, and the copy still names the file
  a.setRoughness(0.9f, 0);
  CHECK(handleOf(engine, a, 0) != shared);
  CHECK_EQ(handleOf(engine, b, 0), shared);
  CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.9f, 1e-6f);
  CHECK_NEAR(materialOf(engine, b).getRoughness(), 0.25f, 1e-6f);
  CHECK_NEAR(materialOf(engine, a).getMetallic(), 0.75f, 1e-6f);
  CHECK_EQ(a.material(0), canonical);
  CHECK_EQ(resourcesOf(engine).materialFilePath(handleOf(engine, a, 0)), std::string());

  // Back to the model file's own material
  CHECK(b.setMaterial("", 1));
  CHECK_EQ(b.material(1), std::string());
  CHECK_EQ(b.material(0), canonical);
  CHECK_NEAR(materialOf(engine, b, 1).getDiffuseColor(), glm::vec3(0, 0, 1), 1e-6f);

  // A file that cannot be read, a part that does not exist and an entity without a model change nothing
  CHECK(!b.setMaterial("materials/does_not_exist.mat.json"));
  CHECK_EQ(b.material(0), canonical);
  CHECK(!b.setMaterial(kRedMetal, 7));
  GameEntity empty = engine.create("Empty", Desc());
  CHECK(!empty.setMaterial(kRedMetal));
  CHECK_EQ(empty.material(), std::string());

  // Frames with the shared material in use go by without trouble, and it outlives an unused frame collection
  steps.step(3, [&engine, b, shared]() {
    CHECK_EQ(handleOf(engine, b, 0), shared);
    CHECK_NEAR(resourcesOf(engine).getMaterial(shared).getRoughness(), 0.25f, 1e-6f);
  });
}

TEST_CASE(material_file_values_and_writing_one_back) {
  const std::string dir = testing::tempDir("material_values");
  const std::string file = dir + "/glass.mat.json";
  writeFile(file, std::string(R"({"format":"keep-material","version":1,)") + R"("shader":")" + kDissolve +
                      R"(","shaderParams":{"dissolve":0.4,"edgeColor":[0,1,0]},)" +
                      R"("color":[0.5,0.5,1,0.8],"textures":{"diffuse":")" + kOrm + R"(","occlusion":")" + kOrm +
                      R"("},"metallic":0.1,"roughness":0.6,"occlusionStrength":0.5,)" +
                      R"("emission":{"color":[1,0.5,0],"strength":2},"alpha":"mask","alphaCutoff":0.3,)" +
                      R"("doubleSided":true,"screenReflections":false,"refraction":0.2})");
  GameEntity a = engine.create("A", Desc("box"));
  CHECK(a.setMaterial(file));
  const Material &m = materialOf(engine, a);
  CHECK_EQ(m.getShaderPath(), std::string(kDissolve));
  CHECK_NEAR(std::get<float>(*a.shaderParam("dissolve")), 0.4f, 1e-6f);
  CHECK_NEAR(std::get<glm::vec3>(*a.shaderParam("edgeColor")), glm::vec3(0, 1, 0), 1e-6f);
  CHECK(m.hasDiffuseTexture());
  CHECK(bool(m.getOcclusion()));
  CHECK_NEAR(glm::vec3(m.getBaseColorFactor()), glm::vec3(0.5f, 0.5f, 1.0f), 1e-6f); // tints the texture
  CHECK_NEAR(m.getBaseColorFactor().a, 0.8f, 1e-6f);
  CHECK_NEAR(m.getMetallic(), 0.1f, 1e-6f);
  CHECK_NEAR(m.getRoughness(), 0.6f, 1e-6f);
  CHECK_NEAR(m.getOcclusionStrength(), 0.5f, 1e-6f);
  CHECK_NEAR(m.getEmissionColor(), glm::vec3(1, 0.5f, 0), 1e-6f);
  CHECK_NEAR(m.getEmissionStrength(), 2.0f, 1e-6f);
  CHECK(m.getBaseAlphaMode() == AlphaMode::Mask);
  CHECK_NEAR(m.getAlphaCutoff(), 0.3f, 1e-6f);
  CHECK(m.isDoubleSided());
  CHECK(!m.screenReflections());
  CHECK_NEAR(m.getRefraction(), 0.2f, 1e-6f);
  CHECK(m.getSurface() != 0); // drawn with the file's shader

  // Written back and read again: the same material
  const std::string copy = dir + "/copy.mat.json";
  CHECK(resourcesOf(engine).saveMaterialFile(handleOf(engine, a), copy));
  GameEntity b = engine.create("B", Desc("box"));
  CHECK(b.setMaterial(copy));
  CHECK(handleOf(engine, b) != handleOf(engine, a)); // another file, another material
  const Material &n = materialOf(engine, b);
  CHECK_EQ(n.getShaderPath(), m.getShaderPath());
  CHECK_NEAR(std::get<float>(*b.shaderParam("dissolve")), 0.4f, 1e-6f);
  CHECK_EQ(n.getDiffuse(), m.getDiffuse());
  CHECK_EQ(n.getOcclusion(), m.getOcclusion());
  CHECK_NEAR(glm::vec3(n.getBaseColorFactor()), glm::vec3(m.getBaseColorFactor()), 1e-6f);
  CHECK_NEAR(n.getBaseColorFactor().a, m.getBaseColorFactor().a, 1e-6f);
  CHECK_NEAR(n.getMetallic(), m.getMetallic(), 1e-6f);
  CHECK_NEAR(n.getRoughness(), m.getRoughness(), 1e-6f);
  CHECK_NEAR(n.getOcclusionStrength(), m.getOcclusionStrength(), 1e-6f);
  CHECK_NEAR(n.getEmissionColor(), m.getEmissionColor(), 1e-6f);
  CHECK_NEAR(n.getEmissionStrength(), m.getEmissionStrength(), 1e-6f);
  CHECK(n.getBaseAlphaMode() == AlphaMode::Mask);
  CHECK_NEAR(n.getAlphaCutoff(), m.getAlphaCutoff(), 1e-6f);
  CHECK(n.isDoubleSided());
  CHECK(!n.screenReflections());
  CHECK_NEAR(n.getRefraction(), m.getRefraction(), 1e-6f);

  // A color without a diffuse texture is the color itself
  const std::string plain = dir + "/plain.mat.json";
  writeFile(plain, R"({"color":[0.2,0.4,0.6,0.5]})");
  CHECK(b.setMaterial(plain));
  CHECK(!materialOf(engine, b).hasDiffuseTexture());
  CHECK_NEAR(materialOf(engine, b).getDiffuseColor(), glm::vec3(0.2f, 0.4f, 0.6f), 1e-6f);
  CHECK_NEAR(glm::vec3(materialOf(engine, b).getBaseColorFactor()), glm::vec3(1.0f), 1e-6f);
  CHECK_NEAR(materialOf(engine, b).getBaseColorFactor().a, 0.5f, 1e-6f);
}

TEST_CASE(material_file_wrong_values_keep_their_defaults) {
  const std::string dir = testing::tempDir("material_wrong");
  const std::string file = dir + "/wrong.mat.json";
  writeFile(file, R"({"color":"red","metallic":"high","roughness":0.4,"textures":{"diffuse":3},)"
                  R"("emission":5,"alpha":"sometimes","doubleSided":1,"shader":7})");
  const std::string broken = dir + "/broken.mat.json";
  writeFile(broken, "{ not json");
  GameEntity a = engine.create("A", Desc("box"));
  CHECK(a.setMaterial(file));
  const Material &m = materialOf(engine, a);
  const Material defaults;
  CHECK_NEAR(m.getRoughness(), 0.4f, 1e-6f); // the one good value
  CHECK_NEAR(m.getMetallic(), defaults.getMetallic(), 1e-6f);
  CHECK_NEAR(m.getDiffuseColor(), defaults.getDiffuseColor(), 1e-6f);
  CHECK(!m.hasDiffuseTexture());
  CHECK(m.getBaseAlphaMode() == AlphaMode::Opaque);
  CHECK(!m.isDoubleSided());
  CHECK_EQ(m.getShaderPath(), std::string());

  const uint32_t before = handleOf(engine, a);
  CHECK(!a.setMaterial(broken));
  CHECK(!a.setMaterial(broken)); // warned once, still refused
  CHECK_EQ(handleOf(engine, a), before);
}

TEST_CASE(material_file_scene_round_trip) {
  const std::string dir = testing::tempDir("material_scene");
  const std::string scene = dir + "/scene.json";
  const std::string model = twoPartModel("material_scene_model");
  GameEntity shared = engine.create("Shared", Desc(model).at(0, 0, 0));
  GameEntity changed = engine.create("Changed", Desc(model).at(3, 0, 0));
  GameEntity plain = engine.create("Plain", Desc(model).at(6, 0, 0));
  CHECK(shared.setMaterial(kRedMetal, 0));
  CHECK(changed.setMaterial(kRedMetal));
  changed.setRoughness(0.9f, 1);
  changed.setShader(kDissolve, 1);
  CHECK(testing::saveWholeScene(engine, scene));

  // The file holds the link and only what was changed on top of it
  std::ifstream in(scene);
  const nlohmann::json data = nlohmann::json::parse(in);
  for (const nlohmann::json &entity : data["entities"]) {
    if (!entity.contains("components") || !entity["components"].contains("Model"))
      continue;
    const std::string name = entity.value("name", std::string());
    const nlohmann::json parts = entity["components"]["Model"].value("parts", nlohmann::json::array());
    if (name == "Shared") {
      CHECK_EQ(parts.size(), size_t(1));
      CHECK_EQ(parts[0]["material"].get<std::string>(), ResourceSystem::canonicalMaterialPath(kRedMetal));
      CHECK(!parts[0].contains("roughness"));
      CHECK(!parts[0].contains("color"));
    } else if (name == "Changed") {
      CHECK_EQ(parts.size(), size_t(2));
      CHECK(!parts[0].contains("roughness"));
      CHECK(!parts[0].contains("shader"));
      CHECK_NEAR(parts[1]["roughness"].get<float>(), 0.9f, 1e-6f);
      CHECK(!parts[1].contains("metallic")); // the file's own value
      CHECK_EQ(parts[1]["shader"].get<std::string>(), std::string(kDissolve));
    } else if (name == "Plain") {
      CHECK(parts.empty());
    }
  }

  shared.destroy();
  changed.destroy();
  plain.destroy();
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    GameEntity shared = engine.find("Shared");
    GameEntity changed = engine.find("Changed");
    GameEntity plain = engine.find("Plain");
    CHECK(shared.valid() && changed.valid() && plain.valid());
    const std::string canonical = ResourceSystem::canonicalMaterialPath(kRedMetal);
    const uint32_t file = *resourcesOf(engine).loadMaterialFile(kRedMetal);
    CHECK_EQ(handleOf(engine, shared, 0), file);
    CHECK_EQ(shared.material(1), std::string());
    CHECK_EQ(handleOf(engine, changed, 0), file); // unchanged on top: the shared material again
    CHECK(handleOf(engine, changed, 1) != file);
    CHECK_EQ(changed.material(1), canonical);
    CHECK_NEAR(materialOf(engine, changed, 1).getRoughness(), 0.9f, 1e-6f);
    CHECK_NEAR(materialOf(engine, changed, 1).getMetallic(), 0.75f, 1e-6f);
    CHECK_EQ(changed.shader(1), std::string(kDissolve));
    CHECK_EQ(plain.material(0), std::string());
  });
}

TEST_CASE(material_file_saved_over_updates_its_users) {
  const std::string dir = testing::tempDir("material_save_over");
  const std::string file = dir + "/stone.mat.json";
  writeFile(file, R"({"color":[0.5,0.5,0.5],"roughness":0.8})");
  GameEntity a = engine.create("A", Desc("box"));
  GameEntity b = engine.create("B", Desc("box").at(3, 0, 0));
  GameEntity own = engine.create("Own", Desc("box").at(6, 0, 0));
  CHECK(a.setMaterial(file));
  CHECK(b.setMaterial(file));
  CHECK(own.setMaterial(file));
  own.setRoughness(0.1f); // a copy of its own
  const uint32_t shared = handleOf(engine, a);

  // A changes its copy and saves it as the file: B, still on the file, shows it; Own keeps its copy
  a.setRoughness(0.3f);
  a.setShader(kDissolve);
  CHECK(resourcesOf(engine).saveMaterialFile(handleOf(engine, a), file));
  CHECK_EQ(handleOf(engine, b), shared);
  CHECK_NEAR(materialOf(engine, b).getRoughness(), 0.3f, 1e-6f);
  CHECK_EQ(b.shader(), std::string(kDissolve));
  CHECK_EQ(resourcesOf(engine).materialFilePath(shared), ResourceSystem::canonicalMaterialPath(file));
  CHECK_NEAR(materialOf(engine, own).getRoughness(), 0.1f, 1e-6f);
  CHECK(!resourcesOf(engine).saveMaterialFile(handleOf(engine, a), ""));
  steps.step(2, [b]() { CHECK_EQ(b.shader(), std::string(kDissolve)); });
}

TEST_CASE(material_file_prefab_instances) {
  const std::string dir = testing::tempDir("material_prefab");
  const std::string prefab = dir + "/crate.json";
  const std::string scene = dir + "/scene.json";

  GameEntity crate = engine.create("Crate", Desc("box"));
  CHECK(crate.setMaterial(kRedMetal));
  auto &serializer = engine.getSceneSerializer();
  CHECK(serializer.applyInstance(crate.id(), prefab));
  crate.destroy();

  const Entity first = serializer.instantiate(prefab)[0];
  const Entity second = serializer.instantiate(prefab)[0];
  engine.get<Transform>(second).position = glm::vec3(4, 0, 0);
  GameEntity one(engine, first), two(engine, second);
  const uint32_t file = *resourcesOf(engine).loadMaterialFile(kRedMetal);
  CHECK_EQ(handleOf(engine, one), file);
  CHECK_EQ(handleOf(engine, two), file);
  CHECK(serializer.instanceOverrides(first).empty());

  // One instance changes its part on top of the file: an override the other does not share
  two.setRoughness(0.9f);
  CHECK(!serializer.instanceOverrides(second).empty());
  CHECK(serializer.instanceOverrides(first).empty());

  CHECK(testing::saveWholeScene(engine, scene));
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine, file]() {
    int onFile = 0, changed = 0;
    engine.getComponentManager().forEachComponent<Model>([&](Entity entity, Model &model) {
      GameEntity e(engine, entity);
      CHECK_EQ(e.material(), ResourceSystem::canonicalMaterialPath(kRedMetal));
      if (model.materialHandles[0] == file) {
        ++onFile;
      } else {
        ++changed;
        CHECK_NEAR(materialOf(engine, e).getRoughness(), 0.9f, 1e-6f);
        CHECK_NEAR(materialOf(engine, e).getMetallic(), 0.75f, 1e-6f);
      }
    });
    CHECK_EQ(onFile, 1);
    CHECK_EQ(changed, 1);
  });
}

TEST_CASE(material_file_edits_in_memory_until_saved) {
  const std::string dir = testing::tempDir("material_memory");
  const std::string file = dir + "/wood.mat.json";
  writeFile(file, R"({"color":[0.6,0.4,0.2],"roughness":0.7})");
  GameEntity a = engine.create("A", Desc("box"));
  GameEntity b = engine.create("B", Desc("box").at(3, 0, 0));
  GameEntity own = engine.create("Own", Desc("box").at(6, 0, 0));
  auto &resources = resourcesOf(engine);
  CHECK_EQ(resources.materialFileUsers(file), 0);
  CHECK(a.setMaterial(file));
  CHECK(b.setMaterial(file));
  CHECK(own.setMaterial(file));
  own.setMetallic(1.0f);
  CHECK_EQ(resources.materialFileUsers(file), 2); // the copy is not a user
  CHECK(resources.materialFileJson("materials/not_loaded.mat.json").is_null());

  // The inspector's edit: the shared material changes in memory, every user follows, the file stays as it was
  nlohmann::json edited = resources.materialFileJson(file);
  CHECK_NEAR(edited["roughness"].get<float>(), 0.7f, 1e-6f);
  edited["roughness"] = 0.2f;
  CHECK(resources.setMaterialFileJson(file, edited));
  CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.2f, 1e-6f);
  CHECK_NEAR(materialOf(engine, b).getRoughness(), 0.2f, 1e-6f);
  CHECK_NEAR(materialOf(engine, own).getRoughness(), 0.7f, 1e-6f);
  CHECK_NEAR(materialOf(engine, a).getDiffuseColor(), glm::vec3(0.6f, 0.4f, 0.2f), 1e-6f);
  {
    std::ifstream in(file);
    CHECK_NEAR(nlohmann::json::parse(in)["roughness"].get<float>(), 0.7f, 1e-6f);
  }

  // Revert reads the file again
  CHECK(resources.reloadMaterialFile(file));
  CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.7f, 1e-6f);
  CHECK_EQ(handleOf(engine, a), handleOf(engine, b));
  steps.step(2, [&engine, a]() { CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.7f, 1e-6f); });
}

TEST_CASE(material_tint_scene_round_trip) {
  const std::string dir = testing::tempDir("material_tint");
  const std::string scene = dir + "/scene.json";
  const std::string file = dir + "/tinted.mat.json";
  writeFile(file, std::string(R"({"textures":{"diffuse":")") + kOrm + R"("}})");
  GameEntity a = engine.create("A", Desc("box"));
  CHECK(a.setMaterial(file));
  resourcesOf(engine).setTint(a.id(), 0, glm::vec4(1.0f, 0.5f, 0.25f, 0.75f));
  CHECK(testing::saveWholeScene(engine, scene));
  a.destroy();
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    GameEntity a = engine.find("A");
    CHECK(a.valid());
    CHECK_NEAR(glm::vec3(materialOf(engine, a).getBaseColorFactor()), glm::vec3(1.0f, 0.5f, 0.25f), 1e-6f);
    CHECK_NEAR(materialOf(engine, a).getBaseColorFactor().a, 0.75f, 1e-6f);
    CHECK(materialOf(engine, a).hasDiffuseTexture());
  });
}

TEST_CASE(material_file_created_after_a_failed_try_loads) {
  const std::string file = testing::tempDir("material_late") + "/late.mat.json";
  GameEntity a = engine.create("A", Desc("box"));
  CHECK(!a.setMaterial(file)); // not there yet
  writeFile(file, R"({"roughness":0.35})");
  CHECK(a.setMaterial(file));
  CHECK_NEAR(materialOf(engine, a).getRoughness(), 0.35f, 1e-6f);
}

// A color is a texture, and the GPU's table of them has an end: a color that changes every frame does not fill it
TEST_CASE(colors_nothing_uses_any_more_are_let_go) {
  GameEntity kept = engine.create("Kept", Desc("box"));
  kept.setColor(glm::vec3(1.0f, 0.0f, 0.0f));
  GameEntity box = engine.create("Box", Desc("box"));
  const size_t before = resourcesOf(engine).getTextureCount();
  static constexpr int kPerFrame = 8;
  for (int frame = 0; frame < 100; ++frame)
    steps.step(1, [box, frame]() mutable {
      for (int i = frame * kPerFrame; i < (frame + 1) * kPerFrame; ++i)
        box.setColor(glm::vec3(static_cast<float>(i % 256) / 255.0f, static_cast<float>(i / 256) / 255.0f, 0.5f));
    });
  steps.step(2, [&engine, kept, box, before]() mutable {
    CHECK(resourcesOf(engine).getTextureCount() <= before + ResourceSystem::kColorsMade + kPerFrame);
    // Those in use stay, and one that went can come back
    CHECK_EQ(gpu::descOf(materialOf(engine, kept).getDiffuse()).width, 1);
    CHECK_EQ(gpu::descOf(materialOf(engine, box).getDiffuse()).width, 1);
    box.setColor(glm::vec3(0.0f, 0.0f, 0.5f));
    CHECK_EQ(gpu::descOf(materialOf(engine, box).getDiffuse()).width, 1);
  });
}
