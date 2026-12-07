// The ragdoll editor: going limp from the Properties panel's path (Engine::setRagdoll), the Show ragdolls debug view,
// and the overrides it edits and saves (the format the reader takes, round-tripped through a temporary file).

#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "systems/physicsSystem.h"
#include "systems/ragdollDescription.h"
#include "systems/ragdollSystem.h"
#include "systems/resourceSystem.h"
#include "systems/stateSystem.h"
#include "testing.h"
#include <fstream>
#include <imgui/imgui.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <sstream>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kIdle = "../tests/fixtures/animators/footik_none.json";

// The character and its model, the way the ragdoll tests build them
GameEntity makeKnight(Engine &engine, const std::string &name) {
  GameEntity body = engine.create(name, Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create(name + " Model", Desc(kKnight).at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator(kIdle);
  return model;
}

RagdollSystem &ragdolls(Engine &engine) { return engine.getSystemManager().getSystem<RagdollSystem>(); }
EditorUISystem &editor(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }

uint32_t meshOf(Engine &engine, Entity model) { return engine.get<Model>(model).meshHandle; }

const Skeleton &skeletonOf(Engine &engine, uint32_t mesh) {
  return engine.getSystemManager().getSystem<ResourceSystem>().getMesh(mesh).getAnimation()->skeleton;
}

int boneIndex(const RagdollDescription &description, const std::string &name) {
  for (size_t i = 0; i < description.bones.size(); ++i)
    if (description.bones[i].name == name)
      return static_cast<int>(i);
  return -1;
}

// The vertices ImGui drew last frame (the debug view draws into the background list)
int drawnVertices() {
  const ImDrawData *data = ImGui::GetDrawData();
  return data ? data->TotalVtxCount : 0;
}

std::string tempFile(const std::string &dir, const std::string &name) { return dir + "/" + name; }
} // namespace

TEST_CASE(ragdoll_editor_go_limp_and_get_up_through_the_engine_path) {
  makeKnight(engine, "Limp");
  GameEntity model = engine.find("Limp Model");
  steps.step(2, [&engine, model]() {
    CHECK(!engine.isRagdoll(model.id()));
    CHECK(engine.setRagdoll(model.id(), true, RagdollOptions()));
    CHECK(engine.isRagdoll(model.id()));
  });
  steps.step(2, [&engine, model]() {
    // Get up blends back for a while: the bodies are gone at once, so it is no longer limp
    RagdollOptions options;
    options.blendBack = 0.5f;
    CHECK(engine.setRagdoll(model.id(), false, options));
    CHECK(!engine.isRagdoll(model.id()));
  });
}

TEST_CASE(ragdoll_editor_debug_view_draws_the_bones_and_the_limp_bodies) {
  makeKnight(engine, "Viewed");
  GameEntity model = engine.find("Viewed Model");
  auto off = std::make_shared<int>(0);
  steps.step(0, [&engine, model]() {
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    editor(engine).setMaximized(true);
    editor(engine).selectedEntity = model.id();
    CHECK(!editor(engine).showRagdolls());
  });
  steps.step(4, [&engine, off]() { *off = drawnVertices(); });
  steps.step(1, [&engine]() { editor(engine).setShowRagdolls(true); });
  steps.step(4, [&engine, off]() {
    // The standing knight's bones: a capsule is ~150 vertices here, one per bone
    CHECK(drawnVertices() > *off + 100);
  });
  steps.step(1, [&engine, model]() { CHECK(engine.setRagdoll(model.id(), true, RagdollOptions())); });
  steps.step(4, [&engine, off]() {
    // Limp: the bodies are drawn in its place, so the view still adds the capsules
    CHECK(drawnVertices() > *off + 100);
  });
}

// An overrides file edited by hand with a value of the wrong type: no ragdoll, and why, not an exception
TEST_CASE(ragdoll_overrides_of_the_wrong_type_give_no_ragdoll_and_say_why) {
  makeKnight(engine, "Typed");
  GameEntity model = engine.find("Typed Model");
  const uint32_t mesh = meshOf(engine, model.id());
  const Skeleton &skeleton = skeletonOf(engine, mesh);
  const Mesh &meshData = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(mesh);
  const nlohmann::json overrides = nlohmann::json::parse(R"({"feet": "yes", "mass": "seventy"})");
  const RagdollDescription described = describeRagdoll(skeleton, meshData.getBoundsMin(), meshData.getBoundsMax(), &overrides);
  CHECK(!described.valid());
  CHECK(described.error.find("wrong type") != std::string::npos);
}

TEST_CASE(ragdoll_editor_saved_radius_round_trips_and_keeps_the_other_bones) {
  makeKnight(engine, "Saved");
  GameEntity model = engine.find("Saved Model");
  const uint32_t mesh = meshOf(engine, model.id());
  const Skeleton &skeleton = skeletonOf(engine, mesh);
  const Mesh &meshData = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(mesh);
  const RagdollDescription defaults = describeRagdoll(skeleton, meshData.getBoundsMin(), meshData.getBoundsMax(), nullptr);
  if (!(defaults.valid())) {
    CHECK(defaults.valid());
    return;
  }

  // Edit one bone's radius the way the panel does: the override object, then the description it regenerates
  nlohmann::json overrides = ragdolls(engine).overridesOf(mesh);
  overrides["bones"]["lowerarm.l"]["radius"] = 0.09f;
  ragdolls(engine).setOverrides(mesh, overrides);

  // Save writes the overrides as edited: only the changed radius (written to a temporary folder, not assets/)
  const nlohmann::json file = ragdolls(engine).overridesOf(mesh);
  CHECK(file.contains("bones"));
  CHECK_EQ(file["bones"].size(), size_t(1));
  CHECK_EQ(file["bones"]["lowerarm.l"].size(), size_t(1));
  const std::string dir = testing::tempDir("ragdoll_editor_save");
  const std::string path = tempFile(dir, "knight.json");
  {
    std::ofstream out(path);
    out << file.dump(2) << "\n";
  }
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  const nlohmann::json reread = nlohmann::json::parse(text.str(), nullptr, false);
  if (!(reread.is_object())) {
    CHECK(reread.is_object());
    return;
  }
  const RagdollDescription loaded = describeRagdoll(skeleton, meshData.getBoundsMin(), meshData.getBoundsMax(), &reread);
  if (!(loaded.bones.size() == defaults.bones.size())) {
    CHECK(loaded.bones.size() == defaults.bones.size());
    return;
  }
  for (size_t i = 0; i < loaded.bones.size(); ++i) {
    const RagdollBoneDescription &bone = loaded.bones[i], &base = defaults.bones[i];
    CHECK(bone.name == base.name);
    if (bone.name == "lowerarm.l") {
      CHECK_NEAR(bone.radius, 0.09f, 1e-5f);
      CHECK_NEAR(bone.length, base.length, 1e-5f);
    } else {
      CHECK_NEAR(bone.radius, base.radius, 1e-5f);
    }
    CHECK_NEAR(bone.mass, base.mass, 1e-4f);
    CHECK_NEAR(bone.swingNormal, base.swingNormal, 1e-5f);
    CHECK_NEAR(bone.twistMin, base.twistMin, 1e-5f);
    CHECK_NEAR(bone.flexMax, base.flexMax, 1e-5f);
  }
  CHECK_NEAR(loaded.mass, defaults.mass, 1e-5f);
  CHECK(loaded.feet == defaults.feet);
}

TEST_CASE(ragdoll_editor_length_and_swing_keys_are_read) {
  makeKnight(engine, "Keys");
  GameEntity model = engine.find("Keys Model");
  const uint32_t mesh = meshOf(engine, model.id());
  const Mesh &meshData = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(mesh);
  const Skeleton &skeleton = skeletonOf(engine, mesh);
  const nlohmann::json overrides = {{"feet", false},
                                    {"mass", 50.0},
                                    {"bones", {{"upperarm.l", {{"length", 0.2}, {"swingNormal", 10.0}, {"swingPlane", 20.0}}}}}};
  const RagdollDescription described = describeRagdoll(skeleton, meshData.getBoundsMin(), meshData.getBoundsMax(), &overrides);
  if (!(described.valid())) {
    CHECK(described.valid());
    return;
  }
  CHECK(!described.feet);
  CHECK_NEAR(described.mass, 50.0f, 1e-5f);
  for (const RagdollBoneDescription &bone : described.bones) {
    CHECK(bone.name.find("toe") == std::string::npos && bone.name.find("foot") == std::string::npos);
    if (bone.name == "upperarm.l") {
      CHECK_NEAR(bone.length, 0.2f, 1e-5f);
      CHECK_NEAR(bone.swingNormal, 10.0f, 1e-5f);
      CHECK_NEAR(bone.swingPlane, 20.0f, 1e-5f);
    }
  }
}

// What Save writes is the file's own content with the edits on top: a skipped bone stays skipped, and a new total
// mass is one key (the bones keep their shares) instead of a mass for every bone
TEST_CASE(ragdoll_editor_save_keeps_the_files_other_keys_and_writes_the_total_mass_once) {
  makeKnight(engine, "Kept");
  GameEntity model = engine.find("Kept Model");
  const uint32_t mesh = meshOf(engine, model.id());
  nlohmann::json overrides = {{"bones", {{"lowerarm.l", {{"skip", true}}}}}};
  ragdolls(engine).setOverrides(mesh, overrides);
  CHECK(boneIndex(*ragdolls(engine).descriptionOf(mesh), "lowerarm.l") < 0);
  overrides = ragdolls(engine).overridesOf(mesh);
  overrides["mass"] = 50.0;
  ragdolls(engine).setOverrides(mesh, overrides);
  const nlohmann::json file = ragdolls(engine).overridesOf(mesh);
  CHECK(file["bones"]["lowerarm.l"].value("skip", false));
  CHECK_EQ(file["bones"].size(), size_t(1));
  CHECK_NEAR(ragdolls(engine).descriptionOf(mesh)->mass, 50.0f, 1e-4f);
  CHECK(boneIndex(*ragdolls(engine).descriptionOf(mesh), "lowerarm.l") < 0);
  ragdolls(engine).reloadOverrides(mesh);
}

TEST_CASE(ragdoll_editor_revert_reads_the_file_again) {
  makeKnight(engine, "Reverted");
  GameEntity model = engine.find("Reverted Model");
  const uint32_t mesh = meshOf(engine, model.id());
  const int arm = boneIndex(*ragdolls(engine).descriptionOf(mesh), "lowerarm.l");
  if (!(arm >= 0)) {
    CHECK(arm >= 0);
    return;
  }
  const float original = ragdolls(engine).descriptionOf(mesh)->bones[arm].radius;
  nlohmann::json overrides = ragdolls(engine).overridesOf(mesh);
  overrides["bones"]["lowerarm.l"]["radius"] = 0.5f;
  ragdolls(engine).setOverrides(mesh, overrides);
  CHECK(ragdolls(engine).descriptionOf(mesh)->bones[arm].radius != original);
  ragdolls(engine).reloadOverrides(mesh); // Revert: no file, so the generated description is back
  CHECK_NEAR(ragdolls(engine).descriptionOf(mesh)->bones[arm].radius, original, 1e-6f);
}
