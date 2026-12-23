// Audio occlusion: walls between the active camera (listener) and spatial sounds muffle volume and low-pass cutoff.
// Runs deterministically on miniaudio's null backend with a fixed 1/60 s frame step.

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/collisionLayers.h"
#include "systems/app/cameraSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/physicsSystem.h"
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
    engine.entity(wall->id()).destroy();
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
  lid.setParent(crate);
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
  engine.sound().setOcclusion(false);
  CHECK(!engine.sound().occlusion());
  GameEntity source = makeSpatialSource(engine, "GlobalOff", glm::vec3(0.0f, 1.5f, -8.0f));
  auto raysAfterGlobalOff = std::make_shared<uint64_t>(0);

  steps.step(15, [&engine, source, raysAfterGlobalOff]() mutable {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), uint64_t(0));
    // Re-enable globally, but disable on this source
    engine.sound().setOcclusion(true);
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
  const uint32_t defaultOnly = engine.physics().layers().maskOf({"default"});
  engine.sound().setOcclusionLayers(defaultOnly);
  CHECK_EQ(engine.sound().occlusionLayers(), defaultOnly);
  GameEntity source = makeSpatialSource(engine, "Layered", glm::vec3(0.0f, 1.5f, -8.0f));

  steps.step(15, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    // Include "static" and verify occlusion kicks in
    engine.sound().setOcclusionLayers(engine.physics().layers().maskOf({"default", "static"}));
  });
  steps.step(35, [&engine, source]() { CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.6f, 0.05f); });
}

TEST_CASE(audio_occlusion_one_shot) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  const uint32_t occluded = engine.sound().playAt(kLoopSound, glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 1.0f, true);
  const uint32_t unoccluded = engine.sound().playAt(kLoopSound, glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 1.0f, false);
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
    engine.setToggle(Toggle::Paused, true);
    // Remove the wall while paused: occlusion must still hold and cast no rays
    engine.entity(wall.id()).destroy();
    physics(engine).syncBodies();
    *raysBeforePause = audio(engine).occlusionRayCount();
  });
  steps.step(20, [&engine, source, occBeforePause, raysBeforePause]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), *occBeforePause, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), *raysBeforePause);
    engine.setToggle(Toggle::Paused, false);
  });
  steps.step(40, [&engine, source]() { CHECK(audio(engine).entityOcclusion(source.id()) < 0.08f); });
}

TEST_CASE(audio_occlusion_frees_its_filters) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  GameEntity source = makeSpatialSource(engine, "TempSource", glm::vec3(0.0f, 1.5f, -8.0f));
  for (int i = 0; i < 50; ++i)
    CHECK(engine.sound().playAt(kShortSound, glm::vec3(0.0f, 1.5f, -8.0f), 0.5f, 1.0f, true) != 0);

  steps.step(1, [&engine, source]() {
    CHECK(audio(engine).activeFilterCount() >= size_t(1));
    engine.entity(source.id()).destroy();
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
      "format": "keep-scene",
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

TEST_CASE(audio_occlusion_one_shot_on_wall_surface_is_clear) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  // Wall front face is at z = -4.0 (center z = -4.25, depth = 0.5)
  makeWall(engine, "SurfaceWall", glm::vec3(0.0f, 1.5f, -4.25f), glm::vec3(6.0f, 4.0f, 0.5f));
  // Floor top face is at y = 0.0 (center y = -0.25, height = 0.5)
  makeWall(engine, "SurfaceFloor", glm::vec3(0.0f, -0.25f, -4.0f), glm::vec3(10.0f, 0.5f, 10.0f));
  physics(engine).syncBodies();

  auto wallHitVoice = std::make_shared<uint32_t>(0);
  auto floorStepVoice = std::make_shared<uint32_t>(0);
  steps.step(1, [&engine, wallHitVoice, floorStepVoice]() {
    *wallHitVoice = engine.sound().playAt(kLoopSound, glm::vec3(0.0f, 1.5f, -4.0f), 1.0f, 1.0f, true);
    *floorStepVoice = engine.sound().playAt(kLoopSound, glm::vec3(0.0f, 0.0f, -3.0f), 1.0f, 1.0f, true);
    CHECK(*wallHitVoice != 0);
    CHECK(*floorStepVoice != 0);
    CHECK_NEAR(audio(engine).voiceOcclusion(*wallHitVoice), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).voiceOcclusion(*floorStepVoice), 0.0f, 1e-5f);
  });
  steps.step(10, [&engine, wallHitVoice, floorStepVoice]() {
    CHECK_NEAR(audio(engine).voiceOcclusion(*wallHitVoice), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).voiceOcclusion(*floorStepVoice), 0.0f, 1e-5f);
  });
}

TEST_CASE(audio_occlusion_one_shot_occluded_before_start) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();

  // Wait one frame so the listener is active, then fire a one-shot behind the wall and check immediately
  steps.step(1, [&engine]() {
    const uint32_t voice = engine.sound().playAt(kLoopSound, glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 1.0f, true);
    CHECK(voice != 0);
    CHECK_NEAR(audio(engine).voiceOcclusion(voice), 0.6f, 0.05f);
    CHECK(audio(engine).voiceVolume(voice) < 0.7f);
    CHECK(audio(engine).voiceCutoff(voice) < 3000.0f);
  });
}

TEST_CASE(audio_occlusion_per_frame_budget_caps_measurements) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  for (int i = 0; i < 100; ++i)
    makeSpatialSource(engine, "S" + std::to_string(i),
                      glm::vec3(static_cast<float>(i % 10) - 4.5f, 1.5f, -3.0f - static_cast<float>(i / 10)));

  auto prevRays = std::make_shared<uint64_t>(0);
  // First frame: at most 16 measurements (each casts 1 ray in clear space)
  steps.step(1, [&engine, prevRays]() {
    const uint64_t rays = audio(engine).occlusionRayCount();
    CHECK(rays > 0);
    CHECK(rays <= 16);
    *prevRays = rays;
    // Move listener dramatically every frame to try to trigger movement re-measurements
    placeCamera(engine, glm::vec3(5.0f, 1.5f, 0.0f));
  });
  for (int f = 0; f < 5; ++f) {
    steps.step(1, [&engine, prevRays, f]() {
      const uint64_t now = audio(engine).occlusionRayCount();
      CHECK(now - *prevRays <= 16);
      *prevRays = now;
      placeCamera(engine, glm::vec3(f % 2 == 0 ? -5.0f : 5.0f, 1.5f, 0.0f));
    });
  }
}

// Many nearby voices re-checked on every listener move must not starve far voices of their measurements
TEST_CASE(audio_occlusion_budget_reaches_every_voice) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "FarWall", glm::vec3(0.0f, 1.5f, -10.0f), glm::vec3(40.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  for (int i = 0; i < 64; ++i) {
    const float angle = static_cast<float>(i) * 0.098f;
    makeSpatialSource(engine, "Near" + std::to_string(i),
                      glm::vec3(std::cos(angle) * 1.5f, 1.5f, std::sin(angle) * 1.5f));
  }
  auto far = std::make_shared<std::vector<Entity>>();
  for (int i = 0; i < 24; ++i)
    far->push_back(
        makeSpatialSource(engine, "Far" + std::to_string(i), glm::vec3(static_cast<float>(i) - 11.5f, 1.5f, -20.0f))
            .id());

  // The listener jumps 1 m every frame through three spots (never back where it was two frames ago), so every near
  // voice asks for a movement re-check as often as its cooldown allows: more than the budget, every frame
  for (int f = 0; f < 30; ++f)
    steps.step(1, [&engine, f]() { placeCamera(engine, glm::vec3(static_cast<float>(f % 3), 1.5f, 0.0f)); });
  steps.step(1, [&engine, far]() {
    for (Entity e : *far)
      CHECK(audio(engine).entityOcclusion(e) > 0.1f);
  });
}

TEST_CASE(audio_occlusion_resets_beyond_max_distance) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "MovingSource", glm::vec3(0.0f, 1.5f, -8.0f), 1.0f, 15.0f);

  steps.step(10, [&engine, source]() mutable {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.6f, 0.05f);
    CHECK(audio(engine).entityCutoff(source.id()) < 3000.0f);
    source.setPosition(glm::vec3(0.0f, 1.5f, -30.0f));
  });
  steps.step(2, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).entityCutoff(source.id()), 20000.0f, 1e-3f);
  });
}

TEST_CASE(audio_occlusion_resets_when_active_camera_removed) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  makeWall(engine, "Wall", glm::vec3(0.0f, 1.5f, -4.0f), glm::vec3(6.0f, 4.0f, 0.5f));
  physics(engine).syncBodies();
  GameEntity source = makeSpatialSource(engine, "Muffled", glm::vec3(0.0f, 1.5f, -8.0f), 1.0f);

  steps.step(10, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.6f, 0.05f);
    CHECK(audio(engine).entityCutoff(source.id()) < 3000.0f);
    engine.getSystemManager().getSystem<CameraSystem>().removeActiveCamera();
  });
  steps.step(2, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_NEAR(audio(engine).entityCutoff(source.id()), 20000.0f, 1e-3f);
  });
}

TEST_CASE(audio_occlusion_nan_source_position_casts_no_rays) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  GameEntity source = makeSpatialSource(engine, "NaNSource", glm::vec3(nan, 1.5f, -8.0f), 1.0f);

  steps.step(10, [&engine, source]() {
    CHECK_NEAR(audio(engine).entityOcclusion(source.id()), 0.0f, 1e-5f);
    CHECK_EQ(audio(engine).occlusionRayCount(), uint64_t(0));
  });
}

TEST_CASE(audio_occlusion_thin_thick_and_same_body_two_walls) {
  const std::string folder = testing::tempDir("audio_occ_walls");
  const std::string twoWallsObj = folder + "/two_walls.obj";
  {
    // Two parallel quads facing +Z (at z = 0 and z = -2) in one mesh collider
    std::ofstream out(twoWallsObj);
    out << "v -3 -2 0\nv 3 -2 0\nv 3 2 0\nv -3 2 0\n"
        << "f 1 2 3\nf 1 3 4\n"
        << "v -3 -2 -2\nv 3 -2 -2\nv 3 2 -2\nv -3 2 -2\n"
        << "f 5 6 7\nf 5 7 8\n";
  }

  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  // Thin wall (0.5 cm thick) in -X corridor
  makeWall(engine, "ThinWall", glm::vec3(-20.0f, 1.5f, -4.0f), glm::vec3(4.0f, 4.0f, 0.005f));
  // Thick wall (1.0 m thick) in +X corridor
  makeWall(engine, "ThickWall", glm::vec3(20.0f, 1.5f, -4.0f), glm::vec3(4.0f, 4.0f, 1.0f));
  // Single mesh body with two separate walls at z = -3 and z = -5 in center corridor
  RigidBody meshRb;
  meshRb.type = BodyType::Static;
  meshRb.shape = BodyShape::Mesh;
  engine.entities()
      .create("TwoWallMesh")
      .withModel(twoWallsObj, glm::vec3(0.0f, 1.5f, -3.0f))
      .withComponent<RigidBody>(meshRb)
      .build();
  physics(engine).syncBodies();

  GameEntity behindMesh = makeSpatialSource(engine, "BehindTwoMesh", glm::vec3(0.0f, 1.5f, -8.0f), 1.0f);
  steps.step(10, [&engine, behindMesh]() {
    // Two walls on the same mesh body give 2 walls (0.9)
    CHECK_NEAR(audio(engine).entityOcclusion(behindMesh.id()), 0.9f, 0.05f);
    // Move camera to the thin wall corridor
    placeCamera(engine, glm::vec3(-20.0f, 1.5f, 0.0f));
    makeSpatialSource(engine, "BehindThin", glm::vec3(-20.0f, 1.5f, -8.0f), 1.0f);
  });
  steps.step(10, [&engine]() {
    GameEntity behindThin = engine.find("BehindThin");
    CHECK(behindThin.valid());
    CHECK_NEAR(audio(engine).entityOcclusion(behindThin.id()), 0.6f, 0.05f);
    // Move camera to the thick wall corridor
    placeCamera(engine, glm::vec3(20.0f, 1.5f, 0.0f));
    makeSpatialSource(engine, "BehindThick", glm::vec3(20.0f, 1.5f, -8.0f), 1.0f);
  });
  steps.step(10, [&engine]() {
    GameEntity behindThick = engine.find("BehindThick");
    CHECK(behindThick.valid());
    CHECK_NEAR(audio(engine).entityOcclusion(behindThick.id()), 0.6f, 0.05f);
  });
}
