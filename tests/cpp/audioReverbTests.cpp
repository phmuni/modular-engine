// Reverb zones: which mix the listener hears where it stands (weights, priority, smoothing), the effect itself (dry
// pass-through, a tail after an impulse, bypass once it dies away), and the audio system following the camera through
// a zone on miniaudio's null backend.

#include "components/camera.h"
#include "components/componentJson.h"
#include "components/reverbZone.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/audio/audioReverb.h"
#include "systems/audio/audioSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <vector>

namespace {
PlacedReverbZone placed(glm::vec3 position, float radius, float blend, float wet, int priority = 0,
                        float roomSize = 0.6f) {
  PlacedReverbZone zone;
  zone.position = position;
  zone.zone.radius = radius;
  zone.zone.blendDistance = blend;
  zone.zone.wet = wet;
  zone.zone.priority = priority;
  zone.zone.roomSize = roomSize;
  return zone;
}

void placeCamera(Engine &engine, const glm::vec3 &pos) {
  const Entity cam = engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  if (Camera *camera = engine.tryGet<Camera>(cam)) {
    camera->isRelative = false;
    camera->position = pos;
  }
}
} // namespace

TEST_CASE(reverb_zone_weight_fades_over_the_blend) {
  const PlacedReverbZone zone = placed(glm::vec3(0.0f), 10.0f, 4.0f, 0.5f);
  CHECK_NEAR(reverbZoneWeight(zone, glm::vec3(0.0f)), 1.0f, 1e-6f);
  CHECK_NEAR(reverbZoneWeight(zone, glm::vec3(10.0f, 0.0f, 0.0f)), 1.0f, 1e-6f);
  CHECK_NEAR(reverbZoneWeight(zone, glm::vec3(12.0f, 0.0f, 0.0f)), 0.5f, 1e-6f);
  CHECK_NEAR(reverbZoneWeight(zone, glm::vec3(0.0f, 14.0f, 0.0f)), 0.0f, 1e-6f);
  CHECK_NEAR(reverbZoneWeight(zone, glm::vec3(20.0f, 0.0f, 0.0f)), 0.0f, 1e-6f);
  // No blend: a hard edge
  const PlacedReverbZone hard = placed(glm::vec3(0.0f), 5.0f, 0.0f, 0.5f);
  CHECK_NEAR(reverbZoneWeight(hard, glm::vec3(5.0f, 0.0f, 0.0f)), 1.0f, 1e-6f);
  CHECK_NEAR(reverbZoneWeight(hard, glm::vec3(5.01f, 0.0f, 0.0f)), 0.0f, 1e-6f);
}

TEST_CASE(reverb_at_mixes_zones_by_priority) {
  // Outside every zone: no reverb
  CHECK_NEAR(reverbAt({}, glm::vec3(0.0f)).wet, 0.0f, 1e-6f);
  CHECK_NEAR(reverbAt({placed(glm::vec3(100.0f), 5.0f, 1.0f, 0.5f)}, glm::vec3(0.0f)).wet, 0.0f, 1e-6f);

  // Half into one zone's blend: half its wet, its own room (no room under it to fade from)
  const ReverbMix half = reverbAt({placed(glm::vec3(0.0f), 10.0f, 4.0f, 0.6f, 0, 0.9f)}, glm::vec3(12.0f, 0.0f, 0.0f));
  CHECK_NEAR(half.wet, 0.3f, 1e-5f);
  CHECK_NEAR(half.roomSize, 0.9f, 1e-5f);

  // A room (priority 1) inside a cave (priority 0): fully in the room, the room wins whichever comes first in the list
  const PlacedReverbZone cave = placed(glm::vec3(0.0f), 50.0f, 5.0f, 0.55f, 0, 0.95f);
  const PlacedReverbZone room = placed(glm::vec3(0.0f), 4.0f, 2.0f, 0.2f, 1, 0.3f);
  for (const auto &zones : {std::vector<PlacedReverbZone>{cave, room}, std::vector<PlacedReverbZone>{room, cave}}) {
    const ReverbMix inRoom = reverbAt(zones, glm::vec3(1.0f, 0.0f, 0.0f));
    CHECK_NEAR(inRoom.wet, 0.2f, 1e-5f);
    CHECK_NEAR(inRoom.roomSize, 0.3f, 1e-5f);
    // Halfway out of the room's blend: between the room and the cave
    const ReverbMix doorway = reverbAt(zones, glm::vec3(5.0f, 0.0f, 0.0f));
    CHECK_NEAR(doorway.wet, 0.375f, 1e-5f);
    CHECK_NEAR(doorway.roomSize, 0.625f, 1e-5f);
    // Out of the room: the cave alone
    const ReverbMix inCave = reverbAt(zones, glm::vec3(20.0f, 0.0f, 0.0f));
    CHECK_NEAR(inCave.wet, 0.55f, 1e-5f);
    CHECK_NEAR(inCave.roomSize, 0.95f, 1e-5f);
  }

  // Out-of-range values are clamped, NaN is none, a zone with a NaN radius reaches nowhere
  CHECK_NEAR(reverbAt({placed(glm::vec3(0.0f), 5.0f, 0.0f, 7.0f)}, glm::vec3(0.0f)).wet, 1.0f, 1e-6f);
  const ReverbMix broken = reverbAt({placed(glm::vec3(0.0f), 5.0f, 2.0f, NAN, 0, 5.0f)}, glm::vec3(6.0f, 0.0f, 0.0f));
  CHECK_NEAR(broken.wet, 0.0f, 1e-6f);
  CHECK_NEAR(broken.roomSize, 1.0f, 1e-6f);
  CHECK_NEAR(reverbAt({placed(glm::vec3(0.0f), NAN, 2.0f, 0.5f)}, glm::vec3(0.0f)).wet, 0.0f, 1e-6f);
}

TEST_CASE(reverb_smoothing_is_frame_rate_independent) {
  ReverbMix target;
  target.wet = 0.5f;
  target.roomSize = 0.9f;
  // From silence the room jumps, the loudness fades
  ReverbMix first = smoothReverb(ReverbMix{}, target, 1.0f / 60.0f);
  CHECK_NEAR(first.roomSize, 0.9f, 1e-6f);
  CHECK(first.wet > 0.0f && first.wet < 0.5f);

  // Half a second in 60 or in 10 frames lands at the same place, and past the 0.25 s settle time
  ReverbMix fast, slow;
  for (int i = 0; i < 30; ++i)
    fast = smoothReverb(fast, target, 1.0f / 60.0f);
  for (int i = 0; i < 5; ++i)
    slow = smoothReverb(slow, target, 0.1f);
  CHECK_NEAR(fast.wet, slow.wet, 1e-4f);
  CHECK(std::fabs(fast.wet - 0.5f) < 0.025f);

  // Zero or broken dt: straight to the target
  CHECK(smoothReverb(ReverbMix{}, target, 0.0f) == target);
  CHECK(smoothReverb(ReverbMix{}, target, NAN) == target);
  // A broken current value does not stick
  ReverbMix poisoned;
  poisoned.wet = NAN;
  CHECK(smoothReverb(poisoned, target, 1.0f / 60.0f) == target);
}

TEST_CASE(zone_reverb_passes_through_dry_and_rings_when_wet) {
  constexpr unsigned kRate = 48000;
  ZoneReverb reverb;
  CHECK(!reverb.init(kRate, 6)); // more than stereo is refused
  CHECK(reverb.init(kRate, 2));
  CHECK(reverb.bypassed());

  // Bypassed: untouched, in place too
  std::vector<float> sound(2 * 256);
  for (size_t i = 0; i < sound.size(); ++i)
    sound[i] = std::sin(static_cast<float>(i) * 0.05f) * 0.5f;
  std::vector<float> out = sound;
  reverb.process(out.data(), out.data(), 256);
  CHECK(out == sound);

  // Wet: an impulse leaves a tail long after it
  ReverbMix mix;
  mix.wet = 0.5f;
  mix.roomSize = 0.8f;
  reverb.set(mix);
  CHECK(!reverb.bypassed());
  constexpr unsigned kFrames = kRate / 2;
  std::vector<float> impulse(2 * kFrames, 0.0f);
  impulse[0] = impulse[1] = 1.0f;
  std::vector<float> wet(impulse.size());
  reverb.process(impulse.data(), wet.data(), kFrames);
  float tail = 0.0f;
  for (size_t i = 2 * (kRate / 10); i < wet.size(); ++i) // from 100 ms on
    tail = std::max(tail, std::fabs(wet[i]));
  CHECK(tail > 1e-4f);
  bool finite = true;
  for (float value : wet)
    finite = finite && std::isfinite(value);
  CHECK(finite);

  // Wet back to 0: the dry sound at full while the tail rings out, then bypassed
  mix.wet = 0.0f;
  reverb.set(mix);
  std::vector<float> silence(2 * kFrames, 0.0f), rest(silence.size());
  for (int i = 0; i < 40 && !reverb.bypassed(); ++i)
    reverb.process(silence.data(), rest.data(), kFrames);
  CHECK(reverb.bypassed());

  // Turned on again: no stale echo from before
  mix.wet = 0.5f;
  reverb.set(mix);
  reverb.process(silence.data(), rest.data(), kFrames);
  float stale = 0.0f;
  for (float value : rest)
    stale = std::max(stale, std::fabs(value));
  CHECK(stale < 1e-6f);
}

TEST_CASE(zone_reverb_recovers_from_a_sample_that_is_not_a_number) {
  // One would go round the echoes for good, and every effect would be silent while the listener is in the zone
  ZoneReverb reverb;
  CHECK(reverb.init(48000, 2));
  ReverbMix mix;
  mix.wet = 0.5f;
  reverb.set(mix);
  std::vector<float> sound(2 * 4800, 0.25f), out(sound.size());
  sound[10] = std::nanf("");
  sound[21] = INFINITY;
  reverb.process(sound.data(), out.data(), 4800);
  std::fill(sound.begin(), sound.end(), 0.25f);
  reverb.process(sound.data(), out.data(), 4800);
  bool finite = true;
  for (float value : out)
    finite = finite && std::isfinite(value);
  CHECK(finite);
}

TEST_CASE(zone_reverb_keeps_the_dry_sound_level) {
  // Not bypassed but wet 0 (the tail ringing out): the dry signal comes through at its own level
  ZoneReverb reverb;
  CHECK(reverb.init(48000, 1));
  ReverbMix mix;
  mix.wet = 0.5f;
  reverb.set(mix);
  mix.wet = 0.0f;
  reverb.set(mix);
  std::vector<float> sound(512), out(512);
  for (size_t i = 0; i < sound.size(); ++i)
    sound[i] = std::sin(static_cast<float>(i) * 0.1f) * 0.5f;
  reverb.process(sound.data(), out.data(), 512);
  float worst = 0.0f;
  for (size_t i = 0; i < sound.size(); ++i)
    worst = std::max(worst, std::fabs(out[i] - sound[i]));
  CHECK(worst < 1e-5f);
}

TEST_CASE(reverb_zone_follows_the_listener) {
  placeCamera(engine, glm::vec3(0.0f, 1.5f, 0.0f));
  ReverbZone zone;
  zone.applyPreset("cave");
  zone.radius = 6.0f;
  zone.blendDistance = 2.0f;
  const Entity cave = engine.entities().create("Cave").withTransform(glm::vec3(30.0f, 1.5f, 0.0f)).build();
  engine.entity(cave).setReverbZone(zone);

  steps.step(30, [&engine] {
    CHECK_NEAR(engine.sound().reverb().wet, 0.0f, 1e-6f); // far from the cave
    placeCamera(engine, glm::vec3(30.0f, 1.5f, 0.0f));
  });
  // The mix is smoothed over about 0.25 s of real time (as the music crossfades)
  // (frames can be far shorter than a millisecond: each check waits 2 ms so the frame limit spans seconds)
  steps.until(
      [&engine] {
        SDL_Delay(2);
        return std::fabs(engine.sound().reverb().wet - 0.55f) < 1e-3f;
      },
      "the cave's reverb", 1000);
  steps.step(0, [&engine, cave] {
    CHECK_NEAR(engine.sound().reverb().roomSize, 0.95f, 1e-3f);
    engine.entity(cave).removeReverbZone();
  });
  steps.until(
      [&engine] {
        SDL_Delay(2);
        return engine.sound().reverb().wet == 0.0f;
      },
      "the reverb to fade out", 1000);
  steps.step(0, [&engine, cave] { CHECK(!engine.has<ReverbZone>(cave)); });
}

TEST_CASE(reverb_zone_scene_round_trip) {
  ReverbZone zone;
  zone.applyPreset("bathroom");
  zone.radius = 3.5f;
  zone.priority = 2;
  const Entity id = engine.entities().create("Bath").withTransform(glm::vec3(1.0f, 0.0f, 2.0f)).build();
  engine.entity(id).setReverbZone(zone);
  // What Duplicate and the scene file do: the zone goes through JSON and comes back whole
  auto &serializer = engine.getSceneSerializer();
  const auto pasted = serializer.pasteFromJson(serializer.copyToJson(std::vector<Entity>{id}));
  CHECK_EQ(pasted.size(), size_t(1));
  if (pasted.empty())
    return;
  const ReverbZone *loaded = engine.tryGet<ReverbZone>(pasted.front());
  CHECK(loaded != nullptr);
  if (!loaded)
    return;
  CHECK_NEAR(loaded->radius, 3.5f, 1e-6f);
  CHECK_EQ(loaded->priority, 2);
  CHECK_NEAR(loaded->damping, 0.15f, 1e-6f);
  CHECK_NEAR(loaded->wet, 0.45f, 1e-6f);
}
