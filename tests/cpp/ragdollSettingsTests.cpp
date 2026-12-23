// The Ragdoll component (components/ragdoll.h): its fields saved in scenes and prefabs, startLimp as the game runs, the
// mass scale, a ragdoll file of its own per instance (the fixture in tests/fixtures/ragdolls) and the get-up blend.
// The model is the knight, hung under a capsule like the ragdoll tests do.

#include "components/characterController.h"
#include "components/model.h"
#include "components/ragdoll.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "testing.h"
#include <cmath>
#include <memory>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kIdle = "../tests/fixtures/animators/footik_none.json";
const std::string kThickArm = "../tests/fixtures/ragdolls/thick_arm.json";

void makeFloor(Engine &engine) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
}

// A knight under a capsule at `x`; its model is named `name` + " Model"
GameEntity makeKnight(Engine &engine, const std::string &name, float x) {
  GameEntity body = engine.create(name, Desc().at(x, 1.5f, 0).character());
  GameEntity model = engine.create(name + " Model", Desc(kKnight).at(x, 0.6f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator(kIdle);
  return model;
}

RagdollSystem &ragdolls(Engine &engine) { return engine.getSystemManager().getSystem<RagdollSystem>(); }

// The radius of a bone in the description the entity's ragdoll uses (-1 when there is no such bone)
float boneRadius(Engine &engine, Entity model, const std::string &bone) {
  const RagdollDescription *description = ragdolls(engine).description(model);
  if (!description)
    return -1.0f;
  for (const RagdollBoneDescription &b : description->bones)
    if (b.name == bone)
      return b.radius;
  return -1.0f;
}
} // namespace

TEST_CASE(ragdoll_settings_round_trip_through_a_scene_and_a_prefab) {
  const std::string folder = testing::tempDir("ragdoll_settings");
  GameEntity box = engine.create("Corpse", Desc("box").at(0, 1, 0));
  RagdollSettings settings;
  settings.asset = "ragdolls/boss.json";
  settings.massScale = 2.5f;
  settings.startLimp = true;
  settings.blendBack = 0.25f;
  box.setRagdollSettings(settings);
  const Entity id = box.id();
  CHECK(testing::saveWholeScene(engine, folder + "/scene.json"));
  CHECK(engine.editing().savePrefab(id, folder + "/corpse.json"));

  engine.loadScene(folder + "/scene.json");
  CHECK(engine.isLoadingScene());
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine, folder]() {
    const GameEntity loaded = engine.find("Corpse");
    CHECK(loaded.has("Ragdoll"));
    const RagdollSettings &saved = engine.get<RagdollSettings>(loaded.id());
    CHECK_EQ(saved.asset, std::string("ragdolls/boss.json"));
    CHECK_NEAR(saved.massScale, 2.5f, 1e-5f);
    CHECK(saved.startLimp);
    CHECK_NEAR(saved.blendBack, 0.25f, 1e-5f);
    const GameEntity spawned = engine.spawn(folder + "/corpse.json", glm::vec3(3, 1, 0));
    CHECK(spawned.has("Ragdoll"));
    CHECK_NEAR(engine.get<RagdollSettings>(spawned.id()).massScale, 2.5f, 1e-5f);
  });
}

TEST_CASE(ragdoll_settings_start_limp_makes_a_character_limp_as_the_game_runs) {
  makeFloor(engine);
  GameEntity model = makeKnight(engine, "Corpse", 0);
  RagdollSettings settings;
  settings.startLimp = true;
  engine.find("Corpse").setRagdollSettings(settings);
  CHECK(!model.isRagdoll());
  steps.until([model]() mutable { return model.isRagdoll(); }, "the knight to start limp", 300,
              [model]() mutable { CHECK(model.isRagdoll()); });
}

// Settings changed after the corpse got up (a script tuning its mass) do not make it go limp again
TEST_CASE(ragdoll_settings_changed_after_start_limp_do_not_start_it_again) {
  makeFloor(engine);
  GameEntity model = makeKnight(engine, "Tuned", 0);
  RagdollSettings settings;
  settings.startLimp = true;
  engine.find("Tuned").setRagdollSettings(settings);
  steps.until([model]() mutable { return model.isRagdoll(); }, "the knight to start limp", 300);
  steps.step(0, [&engine, model]() mutable {
    CHECK(model.ragdoll(false));
    RagdollSettings tuned;
    tuned.startLimp = true;
    tuned.massScale = 2.0f;
    engine.find("Tuned").setRagdollSettings(tuned);
  });
  steps.seconds(0.5f, [model]() mutable { CHECK(!model.isRagdoll()); });
}

// A mass scale of 0 or less would make bodies without mass: it is raised to 0.01
TEST_CASE(ragdoll_settings_mass_scale_not_above_zero_is_raised) {
  makeKnight(engine, "Weightless", 0);
  RagdollSettings settings;
  settings.massScale = 0.0f;
  engine.find("Weightless").setRagdollSettings(settings);
  CHECK_NEAR(engine.get<RagdollSettings>(engine.find("Weightless").id()).massScale, 0.01f, 1e-6f);
}

TEST_CASE(ragdoll_settings_without_start_limp_stays_standing) {
  makeFloor(engine);
  GameEntity model = makeKnight(engine, "Standing", 0);
  engine.find("Standing").setRagdollSettings(RagdollSettings());
  steps.seconds(1.0f, [model]() mutable { CHECK(!model.isRagdoll()); });
}

TEST_CASE(ragdoll_settings_mass_scale_multiplies_the_bodies_mass) {
  makeFloor(engine);
  GameEntity light = makeKnight(engine, "Light", -2);
  GameEntity heavy = makeKnight(engine, "Heavy", 2);
  RagdollSettings settings;
  settings.massScale = 2.0f;
  engine.find("Heavy").setRagdollSettings(settings);
  steps.step(2, [light, heavy]() mutable {
    CHECK(light.ragdoll(true));
    CHECK(heavy.ragdoll(true));
  });
  steps.step(1, [&engine, light, heavy]() mutable {
    CHECK(ragdolls(engine).massOf(light.id()) > 0.0f);
    CHECK_NEAR(ragdolls(engine).massOf(heavy.id()), 2.0f * ragdolls(engine).massOf(light.id()), 1e-3f);
  });
}

TEST_CASE(ragdoll_settings_asset_changes_only_its_own_instance) {
  makeFloor(engine);
  GameEntity thick = makeKnight(engine, "Thick", -2);
  GameEntity plain = makeKnight(engine, "Plain", 2);
  RagdollSettings settings;
  settings.asset = kThickArm;
  engine.find("Thick").setRagdollSettings(settings);
  steps.step(2, [thick, plain]() mutable {
    CHECK(thick.ragdoll(true));
    CHECK(plain.ragdoll(true));
  });
  steps.step(1, [&engine, thick, plain]() mutable {
    // Two characters of one model: the file of the first changes its arm, the other keeps the model's own
    CHECK_NEAR(boneRadius(engine, thick.id(), "upperarm.l"), 0.05f, 1e-5f);
    CHECK(boneRadius(engine, plain.id(), "upperarm.l") > 0.0f);
    CHECK(std::fabs(boneRadius(engine, plain.id(), "upperarm.l") - 0.05f) > 1e-2f);
  });
}

TEST_CASE(ragdoll_settings_get_up_without_blend_back_uses_the_components) {
  makeFloor(engine);
  GameEntity model = makeKnight(engine, "Riser", 0);
  RagdollSettings settings;
  settings.blendBack = 1.0f;
  engine.find("Riser").setRagdollSettings(settings);
  steps.step(2, [model]() mutable { CHECK(model.ragdoll(true)); });
  steps.seconds(0.5f, [&engine, model]() mutable {
    CHECK(model.ragdoll(false)); // no options: the component's one-second blend
    CHECK(!model.isRagdoll());   // blending back: no bodies any more, but still there
    CHECK_EQ(ragdolls(engine).count(), size_t(1));
  });
  steps.seconds(1.5f, [&engine]() { CHECK_EQ(ragdolls(engine).count(), size_t(0)); });
}

TEST_CASE(ragdoll_settings_explicit_blend_back_wins_over_the_components) {
  makeFloor(engine);
  GameEntity model = makeKnight(engine, "Quick", 0);
  RagdollSettings settings;
  settings.blendBack = 1.0f;
  engine.find("Quick").setRagdollSettings(settings);
  steps.step(2, [model]() mutable { CHECK(model.ragdoll(true)); });
  steps.seconds(0.2f, [model]() mutable {
    RagdollOptions options;
    options.blendBack = 0.05f;
    CHECK(model.ragdoll(false, options));
  });
  steps.seconds(0.5f, [&engine]() { CHECK_EQ(ragdolls(engine).count(), size_t(0)); });
}
