// The music stack: pushMusic over the base track (playMusic), the highest priority audible and the others paused where
// they were, crossfades, the pause menu's and the editor's pause, and the pop of a track when its entity goes. The
// engine runs miniaudio's null backend in tests, so a track's cursor advances while its stream plays.

#include "engine/engine.h"
#include "scripting/scriptSystem.h"
#include "systems/audio/audioSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <memory>
#include <optional>
#include <sol/sol.hpp>

namespace {
const char *kBase = "sounds/music.wav"; // 8 s: it does not end during a test
const char *kOther = "sounds/blackhole.flac";
constexpr Uint64 kSettleMs = 80;
constexpr int kFrames = 100000;

std::optional<MusicState> track(Engine &engine, uint32_t handle) {
  for (const MusicState &state : engine.sound().musicStack())
    if (state.handle == handle)
      return state;
  return std::nullopt;
}

size_t count(Engine &engine) { return engine.sound().musicStack().size(); }

void waitMs(testing::Steps &steps, Uint64 ms) {
  auto start = std::make_shared<Uint64>(0);
  steps.step(0, [start] { *start = SDL_GetTicks(); });
  steps.until([start, ms] { return SDL_GetTicks() - *start >= ms; }, "time passes", kFrames);
}

struct Handles {
  uint32_t base = 0, a = 0, b = 0, c = 0;
  uint64_t mark = 0;
  float gain = 0.0f;
};
} // namespace

TEST_CASE(music_stack_push_over_nothing_plays_at_once) {
  Engine *game = &engine;
  steps.step(0, [game] {
    MusicOptions options;
    options.priority = 2;
    const uint32_t handle = game->sound().pushMusic(kBase, options);
    CHECK(handle != 0);
    CHECK_EQ(game->sound().currentMusic(), handle);
    auto state = track(*game, handle);
    CHECK(state.has_value());
    if (state) {
      CHECK_EQ(state->gain, 1.0f); // no fade asked for, nothing under it: full volume at once
      CHECK(state->playing);
      CHECK(!state->base);
      CHECK_EQ(state->priority, 2);
    }
    CHECK(game->sound().isMusicPlaying(handle));
    CHECK(game->sound().isMusicPlaying()); // the audible one
    game->sound().stopMusic(handle);
    CHECK_EQ(count(*game), static_cast<size_t>(0));
    CHECK_EQ(game->sound().currentMusic(), 0u);
    CHECK(!game->sound().isMusicPlaying(handle)); // gone from the stack
  });
}

TEST_CASE(music_stack_priority_holds_the_base_and_pop_resumes_it) {
  Engine *game = &engine;
  auto h = std::make_shared<Handles>();
  steps.step(0, [game, h] {
    h->base = game->sound().playMusic(kBase, 0.5f);
    CHECK(h->base != 0);
    CHECK_EQ(game->sound().currentMusic(), h->base);
  });
  steps.until([=] { return track(*game, h->base) && track(*game, h->base)->cursor > 0; }, "the base plays", kFrames);
  steps.step(0, [game, h] {
    MusicOptions options;
    options.priority = 5;
    options.fade = 0.2f;
    h->a = game->sound().pushMusic(kOther, options);
    CHECK(h->a != 0);
    CHECK_EQ(game->sound().currentMusic(), h->a);
  });
  waitMs(steps, 500); // the crossfade (0.2 s) is over
  steps.step(0, [game, h] {
    auto base = track(*game, h->base);
    auto a = track(*game, h->a);
    CHECK(base.has_value() && a.has_value());
    if (!base || !a)
      return;
    CHECK_EQ(a->gain, 1.0f);
    CHECK_EQ(base->gain, 0.0f);
    CHECK(a->playing);
    CHECK(!base->playing); // held: its stream is paused
    CHECK(base->cursor > 0);
    CHECK(game->sound().isMusicPlaying(h->base)); // paused, not gone
    h->mark = base->cursor;
  });
  waitMs(steps, 200);
  steps.step(0, [game, h] {
    CHECK_EQ(track(*game, h->base)->cursor, h->mark); // it stood still under the other track
    CHECK(track(*game, h->a)->cursor > 0);
    game->sound().popMusic(h->a);
    CHECK_EQ(game->sound().currentMusic(), h->base);
    auto leaving = track(*game, h->a);
    CHECK(leaving.has_value() && leaving->leaving); // fading out while the base fades in
  });
  waitMs(steps, 500);
  steps.step(0, [game, h] {
    CHECK(!track(*game, h->a).has_value()); // gone once faded
    auto base = track(*game, h->base);
    CHECK(base.has_value());
    if (!base)
      return;
    CHECK_EQ(base->gain, 1.0f);
    CHECK(base->playing);
    CHECK(base->cursor > h->mark); // went on from where it paused, did not start over
    CHECK_EQ(count(*game), static_cast<size_t>(1));
  });
}

TEST_CASE(music_stack_crossfade_progress) {
  Engine *game = &engine;
  auto h = std::make_shared<Handles>();
  steps.step(0, [game, h] { h->base = game->sound().playMusic(kBase); });
  steps.until([=] { return track(*game, h->base) && track(*game, h->base)->cursor > 0; }, "the base plays", kFrames);
  steps.step(0, [game, h] {
    MusicOptions options;
    options.priority = 1;
    options.fade = 0.8f;
    h->a = game->sound().pushMusic(kOther, options);
    CHECK_EQ(track(*game, h->a)->gain, 0.0f); // starts silent, over the base
  });
  waitMs(steps, 350);
  steps.step(0, [game, h] {
    const float a = track(*game, h->a)->gain;
    const float base = track(*game, h->base)->gain;
    CHECK(a > 0.1f && a < 0.9f);
    CHECK(base > 0.1f && base < 0.9f);
    CHECK(track(*game, h->base)->playing); // still playing: not parked before it is silent
    h->gain = a;
  });
  waitMs(steps, 700);
  steps.step(0, [game, h] {
    CHECK_EQ(track(*game, h->a)->gain, 1.0f);
    CHECK_EQ(track(*game, h->base)->gain, 0.0f);
    CHECK(!track(*game, h->base)->playing);
  });
}

// The highest priority is audible, the newest of equals; a pop falls back down the order
TEST_CASE(music_stack_ties_and_order) {
  Engine *game = &engine;
  steps.step(0, [game] {
    const uint32_t base = game->sound().playMusic(kBase);
    MusicOptions one;
    one.priority = 1;
    one.fade = 0.05f;
    const uint32_t a = game->sound().pushMusic(kOther, one);
    const uint32_t b = game->sound().pushMusic(kBase, one); // same priority, newer
    MusicOptions low = one;
    low.priority = 0;
    const uint32_t c = game->sound().pushMusic(kBase, low); // under both: it does not take over
    CHECK_EQ(count(*game), static_cast<size_t>(4));
    CHECK_EQ(game->sound().currentMusic(), b);
    game->sound().popMusic(c);
    CHECK_EQ(game->sound().currentMusic(), b);
    game->sound().popMusic(999999); // not in the stack: nothing happens
    CHECK_EQ(game->sound().currentMusic(), b);
    game->sound().popMusic(b);
    CHECK_EQ(game->sound().currentMusic(), a);
    MusicOptions negative = one;
    negative.priority = -5; // still over the base, which is below every priority
    const uint32_t d = game->sound().pushMusic(kBase, negative);
    CHECK_EQ(game->sound().currentMusic(), a);
    game->sound().popMusic(a);
    CHECK_EQ(game->sound().currentMusic(), d);
    game->sound().popMusic(d);
    CHECK_EQ(game->sound().currentMusic(), base);
  });
}

TEST_CASE(music_stack_stop_cuts_without_a_fade) {
  Engine *game = &engine;
  steps.step(0, [game] {
    const uint32_t base = game->sound().playMusic(kBase);
    MusicOptions options;
    options.priority = 1;
    const uint32_t a = game->sound().pushMusic(kOther, options);
    CHECK_EQ(game->sound().currentMusic(), a);
    game->sound().stopMusic();           // the audible one
    CHECK(!track(*game, a).has_value()); // no fading copy left behind
    CHECK_EQ(game->sound().currentMusic(), base);
    for (const MusicState &state : game->sound().musicStack())
      CHECK(!state.leaving);
  });
}

// playMusic replaces the base while a pushed track plays: the new base waits paused under it
TEST_CASE(music_stack_new_base_waits_under_a_pushed_track) {
  Engine *game = &engine;
  auto h = std::make_shared<Handles>();
  steps.step(0, [game, h] {
    h->base = game->sound().playMusic(kBase);
    MusicOptions options;
    options.priority = 1;
    options.fade = 0.1f;
    h->a = game->sound().pushMusic(kOther, options);
    h->b = game->sound().playMusic(kBase, 0.7f);
    CHECK(h->b != 0 && h->b != h->base);
    CHECK(!track(*game, h->base).has_value()); // the old base is gone
    CHECK_EQ(game->sound().currentMusic(), h->a);
    CHECK(!track(*game, h->b)->playing);
    CHECK(track(*game, h->b)->base);
    game->sound().stopMusic(h->base); // a handle that was replaced stops nothing
    CHECK(track(*game, h->b).has_value());
    game->sound().popMusic(h->a);
    CHECK_EQ(game->sound().currentMusic(), h->b);
  });
  waitMs(steps, 400);
  steps.step(0, [game, h] {
    CHECK(track(*game, h->b)->playing);
    CHECK_EQ(track(*game, h->b)->gain, 1.0f);
    CHECK_NEAR(track(*game, h->b)->volume, 0.7f, 1e-6f);
  });
}

// The pause menu's pause and the editor's freeze stop the music bus, and a crossfade under way stands still with it
TEST_CASE(music_stack_pauses_with_the_game) {
  Engine *game = &engine;
  engine.sound().setMusicPausesWithGame(true);
  auto h = std::make_shared<Handles>();
  steps.step(0, [game, h] { h->base = game->sound().playMusic(kBase); });
  steps.until([=] { return track(*game, h->base) && track(*game, h->base)->cursor > 0; }, "the base plays", kFrames);
  steps.step(0, [game, h] {
    MusicOptions options;
    options.priority = 1;
    options.fade = 1.5f;
    h->a = game->sound().pushMusic(kOther, options);
  });
  waitMs(steps, 300);
  steps.step(0, [game] { game->setToggle(Toggle::Paused, true); });
  waitMs(steps, kSettleMs);
  steps.step(0, [game, h] {
    h->gain = track(*game, h->a)->gain;
    h->mark = track(*game, h->base)->cursor;
    CHECK(h->gain > 0.0f && h->gain < 1.0f);
    CHECK(!game->getSystemManager().getSystem<AudioSystem>().isBusRunning(AudioSystem::Bus::Music));
  });
  waitMs(steps, 300);
  steps.step(0, [game, h] {
    CHECK_EQ(track(*game, h->a)->gain, h->gain); // the crossfade stood still
    CHECK_EQ(track(*game, h->base)->cursor, h->mark);
    game->setToggle(Toggle::Paused, false);
  });
  waitMs(steps, 300);
  steps.step(0, [game, h] {
    CHECK(track(*game, h->a)->gain > h->gain); // and goes on
    CHECK(game->getSystemManager().getSystem<AudioSystem>().isBusRunning(AudioSystem::Bus::Music));
  });
}

// A track an entity script pushes is popped when the entity goes, and the one below fades back in
TEST_CASE(music_stack_track_of_an_entity_pops_with_it) {
  Engine *game = &engine;
  auto h = std::make_shared<Handles>();
  steps.step(0, [game, h] {
    h->base = game->sound().playMusic(kBase);
    game->scripts().lua().script("last = engine.create('Pusher', { script = '../tests/fixtures/music_entity.lua' })");
  });
  steps.step(3, [game, h] {
    h->a = game->scripts().lua()["game"]["pushed"].get_or<uint32_t>(0);
    CHECK(h->a != 0);
    CHECK_EQ(game->sound().currentMusic(), h->a);
    CHECK_EQ(count(*game), static_cast<size_t>(2));
    game->scripts().lua().script("last:destroy()");
  });
  steps.step(2, [game, h] {
    CHECK_EQ(game->sound().currentMusic(), h->base); // the base is the one to hear again
    auto popped = track(*game, h->a);
    CHECK(!popped.has_value() || popped->leaving); // it fades out, or already has
  });
  waitMs(steps, 500);
  steps.step(0, [game, h] {
    CHECK_EQ(count(*game), static_cast<size_t>(1));
    CHECK_EQ(track(*game, h->base)->gain, 1.0f);
  });
}
