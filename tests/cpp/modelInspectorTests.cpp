// The Properties panel's Model section: what its buttons do to a part on a material file, to an entity's own copy of
// one and to a model file's own material. Set KEEP_TEST_SCREENSHOT to a path without extension to look at each.

#include "components/model.h"
#include "describe.h"
#include "editorWidgets.h"
#include "foundation/core/engine.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/material.h"
#include "systems/editorUISystem.h"
#include "systems/resourceSystem.h"
#include "systems/stateSystem.h"
#include "testing.h"

#include <cstdlib>
#include <fstream>
#include <functional>
#include <string>

using testing::widgets::Path;

namespace {
const char *kPanel = "PropertiesScroll";

std::string materialFile(const char *folder) {
  const std::string file = testing::tempDir(folder) + "/stone.mat.json";
  std::ofstream(file) << R"({"textures":{"diffuse":"../tests/fixtures/pbr/orm.png"},"roughness":0.6})";
  return file;
}

// A widget of the entity's first part
Path ofPart(Path below) {
  Path path{0, std::string("###part")};
  path.insert(path.end(), below.begin(), below.end());
  return path;
}

void pressAnd(testing::Steps &steps, Path widget, std::function<void()> check) {
  steps.step(2, [widget] { testing::widgets::press(kPanel, widget); });
  steps.step(3, std::move(check));
}

void show(testing::Steps &steps, Engine &engine, GameEntity entity, const char *name) {
  steps.step(0, [&engine, entity] { engine.getSystemManager().getSystem<EditorUISystem>().selectOnly(entity.id()); });
  steps.step(4, [] {});
  const char *prefix = std::getenv("KEEP_TEST_SCREENSHOT");
  if (!prefix)
    return;
  for (const float scroll : {0.0f, 1.0e6f}) { // the panel's top, then its end
    const std::string file = std::string(prefix) + "-" + name + (scroll > 0.0f ? "-end.bmp" : ".bmp");
    steps.step(0, [scroll] {
      if (ImGuiWindow *panel = testing::widgets::window(kPanel))
        ImGui::SetScrollY(panel, scroll);
    });
    steps.step(4, [&engine, file] { engine.captureScreenshot(file, 0.0f, false); });
    steps.step(3, [] {});
  }
}
} // namespace

TEST_CASE(model_inspector_buttons_change_the_right_material) {
  const std::string file = materialFile("model_inspector");
  GameEntity shared = engine.create("Shared", Desc("box"));
  GameEntity other = engine.create("Other", Desc("box").at(3, 0, 0));
  CHECK(shared.setMaterial(file) && other.setMaterial(file));
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  auto part = [&engine](GameEntity entity) { return engine.get<Model>(entity.id()).materialHandles[0]; };
  auto unlit = [&resources, part](GameEntity entity) { return resources.getMaterial(part(entity)).isUnlit(); };
  auto fileOf = [&resources, part](GameEntity entity) { return resources.materialFilePath(part(entity)); };

  steps.step(0, [&engine] {
    engine.setWindowSize(1500, 1300);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  });

  // On a shared file every part using it changes; Revert reads the file again
  show(steps, engine, shared, "shared");
  pressAnd(steps, ofPart({std::string("Unlit")}), [=] {
    CHECK(unlit(shared) && unlit(other));
    CHECK_EQ(fileOf(shared), file);
  });
  pressAnd(steps, ofPart({std::string("Revert##material")}), [=] { CHECK(!unlit(shared) && !unlit(other)); });
  pressAnd(steps, ofPart({std::string("Unlit")}), [=] { CHECK(unlit(other)); });
  pressAnd(steps, ofPart({std::string("Save##material")}), [=] {
    std::ifstream in(file);
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}).find("unlit") != std::string::npos);
  });

  // A copy of its own changes alone, until it uses the file again
  pressAnd(steps, ofPart({std::string("Make unique")}), [=] {
    CHECK_EQ(fileOf(shared), "");
    CHECK_EQ(fileOf(other), file);
  });
  pressAnd(steps, ofPart({std::string("Unlit")}), [=] { CHECK(!unlit(shared) && unlit(other)); });
  show(steps, engine, shared, "own");
  pressAnd(steps, ofPart({0, std::string("X")}), [=, &resources] {
    CHECK(!resources.getMaterial(part(shared)).hasDiffuseTexture());
    CHECK(resources.getMaterial(part(other)).hasDiffuseTexture());
  });
  pressAnd(steps, ofPart({std::string("Use the file again")}), [=] { CHECK_EQ(fileOf(shared), file); });

  // The X beside the material: back to the model file's own
  pressAnd(steps, ofPart({std::string("part"), std::string("X")}), [=, &resources] {
    CHECK_EQ(fileOf(shared), "");
    CHECK_EQ(resources.getMaterial(part(shared)).getSourceFile(), "");
  });
  show(steps, engine, shared, "plain");
  pressAnd(steps, ofPart({std::string("Visible")}),
           [=, &engine] { CHECK(!engine.get<Model>(shared.id()).isPartVisible(0)); });
  pressAnd(steps, {std::string("Occludable")}, [=, &engine] { CHECK(!engine.get<Model>(shared.id()).occludable); });
  pressAnd(steps, {std::string("Remove##model")}, [=, &engine] {
    CHECK(!engine.getComponentManager().has<Model>(shared.id()));
    CHECK(engine.getComponentManager().has<Model>(other.id()));
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

// An edit to a shared material file is an undo step of the asset's, "Revert" too, and one to another file is its own
TEST_CASE(model_inspector_material_file_edits_are_undone) {
  const std::string stone = materialFile("model_inspector_undo_a");
  const std::string metal = materialFile("model_inspector_undo_b");
  GameEntity first = engine.create("First", Desc("box"));
  GameEntity second = engine.create("Second", Desc("box").at(3, 0, 0));
  CHECK(first.setMaterial(stone) && second.setMaterial(metal));
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  auto unlit = [&engine, &resources](GameEntity entity) {
    return resources.getMaterial(engine.get<Model>(entity.id()).materialHandles[0]).isUnlit();
  };
  auto history = [&steps](const char *button, std::function<void()> check) {
    steps.step(2, [button] { testing::widgets::press("##PlayToolbar", {std::string(button)}); });
    steps.step(4, std::move(check));
  };
  steps.step(0, [&engine] {
    engine.setWindowSize(1500, 1300);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  });

  show(steps, engine, first, "undo-first");
  pressAnd(steps, ofPart({std::string("Unlit")}), [=] { CHECK(unlit(first)); });
  pressAnd(steps, ofPart({std::string("Revert##material")}), [=] { CHECK(!unlit(first)); });
  show(steps, engine, second, "undo-second");
  pressAnd(steps, ofPart({std::string("Unlit")}), [=] { CHECK(unlit(second) && !unlit(first)); });
  history("Undo", [=] { CHECK(!unlit(second) && !unlit(first)); }); // the second file's edit alone
  history("Undo", [=] { CHECK(unlit(first)); });                     // the revert: the change is back
  history("Undo", [=] { CHECK(!unlit(first)); });                    // the first edit
  history("Redo", [=, &engine] {
    CHECK(unlit(first) && !unlit(second));
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

// Drawing only: many parts with their own textures, levels of detail, and a custom shader with values of each kind
TEST_CASE(model_inspector_draws_many_parts_and_shader_values) {
  const std::string shader = testing::tempDir("model_inspector_shader") + "/values.glsl";
  std::ofstream(shader) << "uniform float amount = 0.5;\nuniform vec2 shift = vec2(1.0, 2.0);\n"
                           "uniform vec3 edgeColor = vec3(1.0, 0.5, 0.0);\nuniform vec3 axis = vec3(0.0, 1.0, 0.0);\n"
                           "uniform vec4 glow = vec4(1.0);\nuniform sampler2D mask;\n"
                           "void surface(inout Surface s) { s.albedo = edgeColor * amount + axis * shift.x + "
                           "glow.rgb * texture(mask, s.uv).r; }\n";
  GameEntity custom = engine.create("Custom", Desc("box"));
  custom.setShader(shader);
  GameEntity parts = engine.create("Parts", Desc("models/tree/pine.glb").at(4, 0, 0));
  steps.step(0, [&engine] {
    engine.setWindowSize(1500, 1300);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  });
  show(steps, engine, custom, "shader");
  show(steps, engine, parts, "parts");
  steps.step(0, [&engine, parts] {
    CHECK(engine.get<Model>(parts.id()).materialHandles.size() > 1);
    testing::widgets::press(kPanel, {1, std::string("###part")}); // the parts of a model of several start closed
  });
  show(steps, engine, parts, "open");
  steps.step(0, [&engine] {
    CHECK_EQ(testing::widgets::opened(kPanel, {1, std::string("###part")}), 1);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}
