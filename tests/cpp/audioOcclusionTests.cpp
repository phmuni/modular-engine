// Audio occlusion: walls between the active camera (listener) and spatial sounds muffle volume and low-pass cutoff.
// Runs deterministically on miniaudio's null backend with a fixed 1/60 s frame step.

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "foundation/core/collisionLayers.h"
#include "foundation/core/engine.h"
#include "systems/audioSystem.h"
#include "systems/cameraSystem.h"
#include "systems/physicsSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <fstream>
#include <memory>
#include <vector>

namespace {
const char *kLoopSound = "sounds/music.wav";
const char *kShortSound = "sounds/ui_hover.wav";

AudioSystem &audio(Engine &engine) { return engine.getSystemManager().getSystem<AudioSystem>(); }
PhysicsSystem &physics(Engine &engine) { return engine.getSystemManager().getSystem<PhysicsSystem>(); }

void placeCamera(Engine &engine, const glm::vec3 &pos) {
  const Entity cam = engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  if (Camera *camera = engine.tryGet<Camera>(cam)) {
    camera->isRelative = false;
    camera->position = pos;
  }
}

GameEntity makeSpatialSource(Engine &engine, const std::string &name, const glm::vec3 &pos, float volume = 0.8f,
                             float maxDistance = 100.0f) {
  AudioSource source;
  source.path = kLoopSound;
  source.volume = volume;
  source.loop = true;
  source.spatial = true;
  source.playing = true;
  source.maxDistance = maxDistance;
  const Entity id = engine.entities().create(name).withTransform(pos).withComponent<AudioSource>(source).build();
  return engine.entity(id);
}

GameEntity makeWall(Engine &engine, const std::string &name, const glm::vec3 &pos, const glm::vec3 &size,
                    BodyType type = BodyType::Static, bool sensor = false, const std::string &layer = "default") {
  RigidBody rb;
  rb.type = type;
  rb.shape = BodyShape::Box;
  rb.size = size;
  rb.sensor = sensor;
  rb.layer = layer;
  const Entity id = engine.entities().create(name).withTransform(pos).withComponent<RigidBody>(rb).build();
  return engine.entity(id);
}
} // namespace

TEST_CASE(audio_occlusion_clear_path_changes_nothing) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  GameEntity source = makeSpatialSource(engine, "Clear", glm::vec3(0.0f, 1.5f, -8.0f), 0.75f);

  steps.step(30, [&engine, source]() {
    const AudioSource &src = engine.get<AudioSource>(source.id());
    CHECK(src.voice != 0);
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).entityCutoff(source.id()), 20000.0f, 1e-3f);
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(0));
    CHECK_NEAR(audio(engine).voiceVolume(src.voice), 0.75f, 1e-4f);
  });
}

TEST_CASE(audio_occlusion_one_wall) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall1", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "BehindOne", glm::vec3(0.0f, 1.5f, -8.0f), 1.0f);

  steps.step(30, [&engine, source]() {
    const float occ = audio(engine).entityOcclusion(source.id());
    const float cutoff = audio(engine).entityCutoff(source.id());
    CHECK_NEAR(occ, 0.6f, 0.05f);
    CHECK(cutoff < 3000.0f);
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(1));
  });
}

TEST_CASE(audio_occlusion_two_walls) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall1", glm::vec3(0.0f, 1.5f, -3.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  makeWall(engine, "Wall2", glm::vec3(0.0f, 1.5f, -6.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "BehindTwo", glm::vec3(0.0f, 1.5f, -10.0f), 1.0f);

  steps.step(30, [&engine, source]() {
    const float occ = audio(engine).entityOcclusion(source.id());
    const float cutoff = audio(engine).entityCutoff(source.id());
    CHECK_NEAR(occ, 0.9f, 0.05f);
    CHECK_NEAR(cutoff, 600.0f, 80.0f);
  });
}

TEST_CASE(audio_occlusion_is_smoothed) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  GameEntity source = makeSpatialSource(engine, "Smoothed", glm::vec3(0.0f, 1.5f, -8.0f), 1.0f);
  auto wall = std::make_shared<GameEntity>();

  // Start clear so initial measurement records 0
  steps.step(2, [&engine, source, wall]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-4f);
    *wall = makeWall(engine, "SuddenWall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
    physics(engine).syncBodies();
  });
  // After one frame, applied occlusion has not jumped straight to 0.6
  steps.step(1, [&engine, source]() { CHECK(audio(engine).entityOcclusion(source.id()) < 0.3f); });
  // After ~0.6 s (36 frames: covers up to 0.1 s stagger + 0.5 s smoothing), settles near 0.6
  steps.step(35, [&engine, source, wall]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.6f, 0.05f);
    engine.destroyEntity(wall->id());
    physics(engine).syncBodies();
  });
  // After removing the wall, returns smoothly toward 0
  steps.step(40, [&engine, source]() { CHECK(audio(engine).entityOcclusion(source.id()) < 0.08f); });
}

TEST_CASE(audio_occlusion_ignores_characters_dynamic_bodies_and_sensors) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  // Dynamic body between listener and source
  makeWall(engine, "DynamicBox", glm::vec3(0.0f, 1.5f, -2.5f), glm::vec3(4.0f, 4.0f, 0.5f), BodyType::Dynamic, false);
  // Static sensor between listener and source
  makeWall(engine, "SensorBox", glm::vec3(0.0f, 1.5f, -4.5f), glm::vec3(4.0f, 4.0f, 0.5f), BodyType::Static, true);
  // Character controller between listener and source
  CharacterController character;
  character.radius = 1.0f;
  character.height = 3.0f;
  engine.entities()
      .create("Character")
      .withTransform(glm::vec3(0.0f, 1.5f, -6.5f))
      .withComponent<CharacterController>(character)
      .build();
  physics(engine).syncBodies();

  GameEntity source = makeSpatialSource(engine, "Unblocked", glm::vec3(0.0f, 1.5f, -10.0f));
  steps.step(30, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(0));
  });
}

TEST_CASE(audio_occlusion_ignores_the_source_itself) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  // Source inside a static crate (same entity) plus a child entity with a static body in front of it
  AudioSource source;
  source.path = kLoopSound;
  source.loop = true;
  source.spatial = true;
  source.playing = true;
  RigidBody crateRb;
  crateRb.type = BodyType::Static;
  crateRb.shape = BodyShape::Box;
  crateRb.size = glm::vec3(2.0f, 2.0f, 2.0f);
  const Entity crateId = engine.entities()
                             .create("Crate")
                             .withTransform(glm::vec3(0.0f, 1.5f, -6.0f))
                             .withComponent<AudioSource>(source)
                             .withComponent<RigidBody>(crateRb)
                             .build();
  GameEntity crate = engine.entity(crateId);

  GameEntity lid = makeWall(engine, "CrateLid", glm::vec3(0.0f, 1.5f, -4.5f), glm::vec3(2.0f, 2.0f, 0.4f));
  engine.setParent(lid.id(), crate.id());
  physics(engine).syncBodies();

  steps.step(30, [&engine, crate]() {
    CHECK_NEAR(audio(engine).entityOcclusion(crate.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(0));
  });
}

TEST_CASE(audio_occlusion_listener_inside_a_body) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  // Static box enclosing the listener
  makeWall(engine, "Enclosure", glm::vec3(0.0f, 1.5f, 0.0f), glm::vec3(3.0f, 3.0f, 3.0f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "Outside", glm::vec3(0.0f, 1.5f, -8.0f));

  steps.step(30, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(0));
  });
}

TEST_CASE(audio_occlusion_off) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  // Global off: no rays cast at all
  engine.setAudioOcclusion(false);
  CHECK(!engine.audioOcclusion());
  GameEntity source = makeSpatialSource(engine, "GlobalOff", glm::vec3(0.0f, 1.5f, -8.0f));
  auto raysAfterGlobalOff = std::make_shared<uint64_t>(0);

  steps.step(15, [&engine, source, raysAfterGlobalOff]() mutable {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), uint64_t(0));
    // Re-enable globally, but disable on this source
    engine.setAudioOcclusion(true);
    source.setAudioOcclusion(false);
    CHECK(!source.audioOcclusion());
    *raysAfterGlobalOff = audio(engine).occlusionRayCount();
  });
  steps.step(15, [&engine, source, raysAfterGlobalOff]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), *raysAfterGlobalOff);
  });
}

TEST_CASE(audio_occlusion_layers) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "StaticWall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f), BodyType::Static, false,
           "static");
  physics(engine).syncBodies();

  // Exclude "static" from occlusion layers
  const uint32_t defaultOnly = engine.layers().maskOf({"default"});
  engine.setAudioOcclusionLayers(defaultOnly);
  CHECK_EQ(engine.audioOcclusionLayers(), defaultOnly);
  GameEntity source = makeSpatialSource(engine, "Layered", glm::vec3(0.0f, 1.5f, -8.0f));

  steps.step(15, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    // Include "static" and verify occlusion kicks in
    engine.setAudioOcclusionLayers(engine.layers().maskOf({"default", "static"}));
  });
  steps.step(35, [&engine, source]() { CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.6f, 0.05f); });
}

TEST_CASE(audio_occlusion_one_shot) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  const uint32_t occluded = engine.playSoundAt(kLoopSound, glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 1.0f, true);
  const uint32_t unoccluded = engine.playSoundAt(kLoopSound, glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 1.0f, false);
  CHECK(occluded != 0);
  CHECK(unoccluded != 0);

  // Occluded from its very first frame (initial measure)
  steps.step(1, [&engine, occluded, unoccluded]() {
    CHECK_NEAR(audio(engine).voiceOcclusion(occluded), 0.6f, 0.05f);
    CHECK(audio(engine).voiceCutoff(occluded) < 3000.0f);
    CHECK_NEAR(audio(engine).voiceOcclusion(unoccluded), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).voiceCutoff(unoccluded), 20000.0f, 1e-3f);
  });
}

TEST_CASE(audio_occlusion_holds_while_paused) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  GameEntity wall = makeWall(engine, "PauseWall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "PausedSource", glm::vec3(0.0f, 1.5f, -8.0f));
  auto occBeforePause = std::make_shared<float>(0.0f);
  auto raysBeforePause = std::make_shared<uint64_t>(0);

  steps.step(5, [&engine, source, wall, occBeforePause, raysBeforePause]() {
    *occBeforePause = audio(engine).entityOcclusion(source.id());
    CHECK_NEAR(*occBeforePause, 0.6f, 0.05f);
    engine.setState(Toggle::Paused, true);
    // Remove the wall while paused: occlusion must still hold and cast no rays
    engine.destroyEntity(wall.id());
    physics(engine).syncBodies();
    *raysBeforePause = audio(engine).occlusionRayCount();
  });
  steps.step(20, [&engine, source, occBeforePause, raysBeforePause]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), *occBeforePause, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), *raysBeforePause);
    engine.setState(Toggle::Paused, false);
  });
  steps.step(40, [&engine, source]() { CHECK(audio(engine).entityOcclusion(source.id()) < 0.08f); });
}

TEST_CASE(audio_occlusion_frees_its_filters) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  GameEntity source = makeSpatialSource(engine, "TempSource", glm::vec3(0.0f, 1.5f, -8.0f));
  for (int i = 0; i < 50; ++i)
    CHECK(engine.playSoundAt(kShortSound, glm::vec3(0.0f, 1.5f, -8.0f), 0.5f, 1.0f, true) != 0);

  steps.step(1, [&engine, source]() {
    CHECK(audio(engine).activeFilterCount() >= size_t(1));
    engine.destroyEntity(source.id());
  });
  // Wait for all 50 short one-shots and the destroyed entity's declick fade to finish
  steps.until([&engine]() { return audio(engine).getVoiceCount() == 0 && audio(engine).activeFilterCount() == 0; },
              "all occluded voices and filter nodes freed", 100000);
  steps.step(1, [&engine]() {
    CHECK_EQ(audio(engine).getVoiceCount(), size_t(0));
    CHECK_EQ(audio(engine).activeFilterCount(), size_t(0));
  });
}

TEST_CASE(audio_occlusion_survives_a_scene_file) {
  const std::string folder = testing::tempDir("audio_occlusion_scene");
  const std::string tempScene = folder + "/roundtrip.json";
  const std::string badScene = folder + "/bad.json";

  GameEntity source = makeSpatialSource(engine, "NoOcc", glm::vec3(0.0f, 1.5f, -5.0f));
  source.setAudioOcclusion(false);
  CHECK(!source.audioOcclusion());
  CHECK(testing::saveWholeScene(engine, tempScene));

  engine.loadScene(tempScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "roundtrip scene loads", 300);
  steps.step(1, [&engine, badScene]() {
    GameEntity loaded = engine.find("NoOcc");
    CHECK(loaded.valid());
    const AudioSource *src = engine.tryGet<AudioSource>(loaded.id());
    CHECK(src != nullptr);
    if (src)
      CHECK(!src->occlusion);

    std::ofstream out(badScene);
    out << R"({
      "format": "modular-engine-scene",
      "version": 2,
      "entities": [
        {
          "name": "BadOcclusion",
          "components": {
            "Transform": {},
            "AudioSource": { "path": "sounds/music.wav", "occlusion": "yes" }
          }
        }
      ]
    })";
    out.close();
    engine.loadScene(badScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "bad scene loads", 300);
  steps.step(1, [&engine]() {
    GameEntity bad = engine.find("BadOcclusion");
    CHECK(bad.valid());
    CHECK(!engine.has<AudioSource>(bad.id()));
  });
}

TEST_CASE(audio_occlusion_stays_out_of_range) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity farSource = makeSpatialSource(engine, "FarAway", glm::vec3(0.0f, 1.5f, -50.0f), 1.0f, 20.0f);

  steps.step(20, [&engine, farSource]() {
    CHECK_NEAR(audio(engine).entityOcclusion(farSource.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), uint64_t(0));
  });
}
