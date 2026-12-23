// Audio: effects and music against the two kinds of pause (the pause menu's Toggle::Paused, the editor's freeze) and
// the time scale. The engine runs miniaudio's null backend in tests: a device that plays at real speed to nowhere, so a
// sound's playback cursor advances while it plays and stands still while its bus is stopped.

#include "components/audioSource.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameTime.h"
#include "systems/audio/audioSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>

namespace {
const char *kSound = "sounds/music.wav"; // eight seconds: it does not end during a test
constexpr Uint64 kSettleMs = 50;         // for the mixing thread to notice a stopped or started group
constexpr Uint64 kSpanMs = 150;          // to watch a cursor stand still (frames can be much faster than audio)
constexpr int kFrames = 100000;          // the limit of a wait on audio; a frame can take well under a millisecond

AudioSystem &audio(Engine &engine) { return engine.getSystemManager().getSystem<AudioSystem>(); }

// What a test follows: the cursor of the effect or of the music
struct Watch {
  bool music = false;
  uint32_t handle = 0;
  uint64_t mark = 0;
};

uint64_t cursor(Engine &engine, const Watch &watch) {
  return watch.music ? audio(engine).musicCursor(watch.handle) : audio(engine).voiceCursor(watch.handle);
}

// Waits `ms` of real time (the audio runs on the clock, the frames do not)
void waitMs(testing::Steps &steps, Uint64 ms) {
  auto start = std::make_shared<Uint64>(0);
  steps.step(0, [start] { *start = SDL_GetTicks(); });
  steps.until([start, ms] { return SDL_GetTicks() - *start >= ms; }, "time passes", kFrames);
}

// Adds steps that wait for the sound to play, apply `pause`, and check the cursor stands (or goes on) meanwhile, then
// that it moves again after `resume`
void checkPausing(Engine &engine, testing::Steps &steps, std::shared_ptr<Watch> watch, bool stands,
                  std::function<void()> pause, std::function<void()> resume) {
  Engine *game = &engine;
  steps.until([=] { return cursor(*game, *watch) > 0; }, "the sound plays", kFrames);
  steps.step(0, [=] { pause(); });
  waitMs(steps, kSettleMs);
  steps.step(0, [=] { watch->mark = cursor(*game, *watch); });
  waitMs(steps, kSpanMs);
  steps.step(0, [=] {
    if (stands)
      CHECK_EQ(cursor(*game, *watch), watch->mark);
    else
      CHECK(cursor(*game, *watch) > watch->mark);
    watch->mark = cursor(*game, *watch);
    resume();
  });
  // It plays again, from where it was
  steps.until([=] { return cursor(*game, *watch) > watch->mark; }, "it plays again", kFrames);
}

// While the editor has the game frozen the app does not update, so no test step runs: a timer thread watches the
// cursor and resumes, as the editor's buttons would (see PausedProbe in runtimeTests.cpp)
struct FrozenProbe {
  Engine *game = nullptr;
  Watch watch;
  std::atomic<int> stage{0}; // 1: first reading taken, 2: second taken and resumed
  uint64_t first = 0, second = 0;
  bool frozen = false, effectsRunning = true, musicRunning = true;
  int waits = 0;        // 10 ms waits for the freeze
  bool settled = false; // the frame that froze it has finished
};

Uint32 SDLCALL readSecondAndResume(void *data, SDL_TimerID, Uint32);

// The pause takes effect at the engine's next frame, which a busy machine can hold back for a while (a CI runner did,
// over 350 ms): wait for the freeze itself, then let the sound stand (or play) 200 ms more
Uint32 SDLCALL readFirst(void *data, SDL_TimerID, Uint32) {
  auto *probe = static_cast<FrozenProbe *>(data);
  if (!probe->game->editing().isFrozen() && ++probe->waits < 300)
    return 10; // again in 10 ms, up to 3 s
  if (!probe->settled) {
    probe->settled = true; // frozen at the start of a frame; the audio stops later in that frame
    return 50;
  }
  SDL_AddTimer(200, readSecondAndResume, probe);
  probe->first = cursor(*probe->game, probe->watch);
  probe->stage = 1;
  return 0;
}

Uint32 SDLCALL readSecondAndResume(void *data, SDL_TimerID, Uint32) {
  auto *probe = static_cast<FrozenProbe *>(data);
  Engine &game = *probe->game;
  probe->second = cursor(game, probe->watch);
  probe->frozen = game.editing().isFrozen();
  probe->effectsRunning = audio(game).isBusRunning(AudioSystem::Bus::Effects);
  probe->musicRunning = audio(game).isBusRunning(AudioSystem::Bus::Music);
  game.editing().resume();
  probe->stage = 2;
  return 0;
}

// Waits for the sound to play, freezes the game (pause()), and checks from the timer thread that the cursor stands
// still (or goes on) for 200 ms; then the game is resumed and the sound must go on
void checkFrozen(Engine &engine, testing::Steps &steps, std::shared_ptr<FrozenProbe> probe, bool stands) {
  Engine *game = &engine;
  probe->game = game;
  steps.until([=] { return cursor(*game, probe->watch) > 0; }, "the sound plays", kFrames);
  steps.step(0, [=] {
    game->editing().pause();
    SDL_AddTimer(50, readFirst, probe.get()); // and that one schedules the second reading
  });
  steps.until([=] { return probe->stage == 2; }, "the probe resumed the game", kFrames);
  steps.step(0, [=] {
    CHECK(probe->frozen);
    CHECK(!game->editing().isFrozen());
    CHECK(probe->first > 0);
    if (stands) {
      CHECK_EQ(probe->second, probe->first);
      CHECK(!(probe->watch.music ? probe->musicRunning : probe->effectsRunning));
    } else {
      CHECK(probe->second > probe->first);
    }
    probe->first = cursor(*game, probe->watch);
  });
  steps.until([=] { return cursor(*game, probe->watch) > probe->first; }, "it plays again",
              kFrames); // plays again, from where it was
}
} // namespace

TEST_CASE(audio_available) {
  CHECK(audio(engine).isAvailable());
  CHECK(engine.sound().musicPausesWithGame()); // music pauses with the pause menu by default
  engine.sound().setMusicPausesWithGame(false);
  CHECK(!engine.sound().musicPausesWithGame());
}

TEST_CASE(audio_effects_pause_with_toggle) {
  auto watch = std::make_shared<Watch>();
  watch->handle = engine.sound().play(kSound);
  CHECK(watch->handle != 0);
  Engine *game = &engine;
  checkPausing(
      engine, steps, watch, true, [game] { game->setToggle(Toggle::Paused, true); },
      [game] { game->setToggle(Toggle::Paused, false); });
  steps.step(0, [game] { CHECK(audio(*game).isBusRunning(AudioSystem::Bus::Effects)); });
}

TEST_CASE(audio_effects_pause_with_editor_pause) {
  engine.editing().play(); // a test under way, then Pause freezes it (PlayMode::Paused)
  auto probe = std::make_shared<FrozenProbe>();
  Engine *game = &engine;
  steps.step(2, [game, probe] {
    CHECK(game->editing().playMode() == EngineEditing::PlayMode::Testing);
    probe->watch.handle = game->sound().play(kSound);
    CHECK(probe->watch.handle != 0);
  });
  checkFrozen(engine, steps, probe, true);
}

// pause() of a running game freezes it without a test (Editing)
TEST_CASE(audio_effects_pause_when_editing) {
  auto probe = std::make_shared<FrozenProbe>();
  probe->watch.handle = engine.sound().play(kSound);
  checkFrozen(engine, steps, probe, true);
}

// With the option off, music plays through the pause menu
TEST_CASE(audio_music_plays_through_pause_when_option_off) {
  engine.sound().setMusicPausesWithGame(false);
  auto watch = std::make_shared<Watch>();
  watch->music = true;
  watch->handle = engine.sound().playMusic(kSound);
  CHECK(watch->handle != 0);
  Engine *game = &engine;
  checkPausing(
      engine, steps, watch, false, [game] { game->setToggle(Toggle::Paused, true); },
      [game] { game->setToggle(Toggle::Paused, false); });
  steps.step(0, [game] { CHECK(audio(*game).isBusRunning(AudioSystem::Bus::Music)); });
}

// The editor's freeze pauses music even with the option off (only the pause menu follows the option)
TEST_CASE(audio_music_pauses_with_editor_freeze_option_off) {
  engine.sound().setMusicPausesWithGame(false);
  auto probe = std::make_shared<FrozenProbe>();
  probe->watch.music = true;
  probe->watch.handle = engine.sound().playMusic(kSound);
  checkFrozen(engine, steps, probe, true);
}

TEST_CASE(audio_music_pauses_with_editor_pause_option_off) {
  engine.sound().setMusicPausesWithGame(false);
  engine.editing().play();
  auto probe = std::make_shared<FrozenProbe>();
  probe->watch.music = true;
  Engine *game = &engine;
  steps.step(2, [game, probe] { probe->watch.handle = game->sound().playMusic(kSound); });
  checkFrozen(engine, steps, probe, true);
}

TEST_CASE(audio_music_pauses_with_toggle) {
  engine.sound().setMusicPausesWithGame(true);
  auto watch = std::make_shared<Watch>();
  watch->music = true;
  watch->handle = engine.sound().playMusic(kSound);
  Engine *game = &engine;
  checkPausing(
      engine, steps, watch, true, [game] { game->setToggle(Toggle::Paused, true); },
      [game] { game->setToggle(Toggle::Paused, false); });
  steps.step(0, [game] { CHECK(audio(*game).isBusRunning(AudioSystem::Bus::Music)); });
}

TEST_CASE(audio_music_pauses_with_editor_pause) {
  engine.sound().setMusicPausesWithGame(true);
  engine.editing().play();
  auto probe = std::make_shared<FrozenProbe>();
  probe->watch.music = true;
  Engine *game = &engine;
  steps.step(2, [game, probe] { probe->watch.handle = game->sound().playMusic(kSound); });
  checkFrozen(engine, steps, probe, true);
}

TEST_CASE(audio_music_pauses_when_editing) {
  engine.sound().setMusicPausesWithGame(true);
  auto probe = std::make_shared<FrozenProbe>();
  probe->watch.music = true;
  probe->watch.handle = engine.sound().playMusic(kSound);
  checkFrozen(engine, steps, probe, true);
}

// Music started while the game is paused (option on) waits for the resume; replacing it keeps it paused
TEST_CASE(audio_music_started_while_paused) {
  engine.sound().setMusicPausesWithGame(true);
  Engine *game = &engine;
  auto watch = std::make_shared<Watch>();
  watch->music = true;
  engine.setToggle(Toggle::Paused, true);
  waitMs(steps, kSettleMs);
  steps.step(0, [game, watch] {
    CHECK(!audio(*game).isBusRunning(AudioSystem::Bus::Music));
    watch->handle = game->sound().playMusic(kSound);
    CHECK(watch->handle != 0);
  });
  waitMs(steps, kSpanMs);
  steps.step(0, [game, watch] {
    CHECK_EQ(cursor(*game, *watch), uint64_t(0));    // not audible: nothing was pulled
    watch->handle = game->sound().playMusic(kSound); // replaced while paused
  });
  waitMs(steps, kSpanMs);
  steps.step(0, [game, watch] {
    CHECK_EQ(cursor(*game, *watch), uint64_t(0));
    game->setToggle(Toggle::Paused, false);
  });
  steps.until([=] { return cursor(*game, *watch) > 0; }, "the music plays after the resume", kFrames);
}

TEST_CASE(audio_music_started_while_paused_option_off) {
  engine.sound().setMusicPausesWithGame(false);
  Engine *game = &engine;
  auto watch = std::make_shared<Watch>();
  watch->music = true;
  engine.setToggle(Toggle::Paused, true);
  waitMs(steps, kSettleMs);
  steps.step(0, [game, watch] { watch->handle = game->sound().playMusic(kSound); });
  steps.until([=] { return cursor(*game, *watch) > 0; }, "the music plays through the pause", kFrames);
}

// Time scale 0 stops the effects but neither pauses nor bends music, with the option on as well
TEST_CASE(audio_time_scale_zero_keeps_music) {
  engine.sound().setMusicPausesWithGame(true);
  auto music = std::make_shared<Watch>();
  music->music = true;
  music->handle = engine.sound().playMusic(kSound);
  auto effect = std::make_shared<Watch>();
  effect->handle = engine.sound().play(kSound);
  Engine *game = &engine;
  steps.until([=] { return cursor(*game, *music) > 0 && cursor(*game, *effect) > 0; }, "both play", kFrames);
  steps.step(0, [game] { game->time().setScale(0.0f); });
  waitMs(steps, kSettleMs);
  steps.step(0, [=] {
    music->mark = cursor(*game, *music);
    effect->mark = cursor(*game, *effect);
    CHECK(audio(*game).isBusRunning(AudioSystem::Bus::Music));
    CHECK(!audio(*game).isBusRunning(AudioSystem::Bus::Effects));
  });
  waitMs(steps, kSpanMs);
  steps.step(0, [=] {
    CHECK(cursor(*game, *music) > music->mark);
    CHECK_EQ(cursor(*game, *effect), effect->mark);
    game->time().setScale(1.0f);
  });
}

// ---- One-shot effects

TEST_CASE(audio_one_shot_ends_and_is_freed) {
  Engine *game = &engine;
  const uint32_t handle = engine.sound().play("sounds/laser.wav");
  const uint32_t placed = engine.sound().playAt("sounds/laser.wav", glm::vec3(3.0f, 0.0f, 0.0f), 0.5f, 1.2f);
  CHECK(handle != 0 && placed != 0 && handle != placed);
  CHECK(engine.sound().isPlaying(handle) && engine.sound().isPlaying(placed));
  CHECK_EQ(audio(engine).getVoiceCount(), size_t(2));
  steps.until([=] { return !game->sound().isPlaying(handle) && !game->sound().isPlaying(placed); }, "they end",
              kFrames);
  steps.until([=] { return audio(*game).getVoiceCount() == 0; }, "they are freed", kFrames);
  steps.step(1, [=] {
    // Handles of sounds that ended are harmless, and are not given again
    game->sound().stop(handle);
    game->sound().setVolume(handle, 0.5f);
    CHECK_EQ(audio(*game).voiceCursor(handle), uint64_t(0));
    const uint32_t next = game->sound().play("sounds/laser.wav");
    CHECK(next != 0 && next != handle && next != placed);
  });
}

TEST_CASE(audio_one_shot_stopped) {
  Engine *game = &engine;
  const uint32_t a = engine.sound().play(kSound), b = engine.sound().play(kSound);
  steps.until([=] { return audio(*game).voiceCursor(a) > 0 && audio(*game).voiceCursor(b) > 0; }, "they play", kFrames);
  steps.step(0, [=] {
    game->sound().stop(a);
    CHECK(!game->sound().isPlaying(a));
    CHECK(game->sound().isPlaying(b)); // the same file, another sound
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    game->sound().stop(0);
    CHECK(game->sound().isPlaying(b));
  });
}

TEST_CASE(audio_missing_files_play_nothing) {
  CHECK_EQ(engine.sound().play("sounds/no_such_sound.wav"), 0u);
  CHECK_EQ(engine.sound().playAt("sounds/no_such_sound.wav", glm::vec3(0.0f)), 0u);
  CHECK_EQ(engine.sound().play(""), 0u);
  CHECK_EQ(engine.sound().playMusic("sounds/no_such_sound.wav"), 0u);
  engine.sound().preload("sounds/no_such_sound.wav");
  CHECK(!engine.sound().isPlaying(0));
  CHECK_EQ(audio(engine).getVoiceCount(), size_t(0));
  engine.entities().create("Radio").withSound("sounds/no_such_sound.wav").build();
  GameEntity entity = engine.find("Radio");
  steps.step(2, [entity, &engine] {
    CHECK(!entity.isAudioPlaying()); // a source without its file does not claim to play
    CHECK_EQ(audio(engine).getVoiceCount(), size_t(0));
  });
}

TEST_CASE(audio_preloaded_sound_plays) {
  Engine *game = &engine;
  engine.sound().preload("sounds/explosion.wav");
  CHECK_EQ(audio(engine).getVoiceCount(), size_t(0)); // loading is not playing
  auto handle = std::make_shared<uint32_t>(0);
  steps.step(2, [=] {
    *handle = game->sound().play("sounds/explosion.wav", 1.0f, 0.2f); // slow, so it is not over in a frame
    CHECK(*handle != 0);
  });
  steps.until([=] { return audio(*game).voiceCursor(*handle) > 0; }, "it plays", kFrames);
}

// ---- Speed

namespace {
// Adds steps that compare how fast two sounds go over a while: `ratio` is the first's speed over the second's
void checkSpeeds(Engine &engine, testing::Steps &steps, std::shared_ptr<Watch> fast, std::shared_ptr<Watch> slow,
                 float ratio) {
  Engine *game = &engine;
  steps.until([=] { return cursor(*game, *fast) > 0 && cursor(*game, *slow) > 0; }, "both play", kFrames);
  waitMs(steps, kSettleMs);
  steps.step(0, [=] {
    fast->mark = cursor(*game, *fast);
    slow->mark = cursor(*game, *slow);
  });
  waitMs(steps, 600);
  steps.step(0, [=] {
    const float a = float(cursor(*game, *fast) - fast->mark), b = float(cursor(*game, *slow) - slow->mark);
    CHECK(b > 0.0f);
    CHECK_NEAR(a / std::max(b, 1.0f), ratio, ratio * 0.35f);
  });
}
} // namespace

TEST_CASE(audio_pitch_is_the_playback_speed) {
  auto fast = std::make_shared<Watch>(), slow = std::make_shared<Watch>();
  fast->handle = engine.sound().play(kSound, 1.0f, 2.0f);
  slow->handle = engine.sound().play(kSound, 1.0f, 1.0f);
  checkSpeeds(engine, steps, fast, slow, 2.0f);
}

// Slow motion slows the effects and leaves the music alone
TEST_CASE(audio_time_scale_slows_effects_not_music) {
  engine.time().setScale(0.5f);
  auto music = std::make_shared<Watch>(), effect = std::make_shared<Watch>();
  music->music = true;
  music->handle = engine.sound().playMusic(kSound);
  effect->handle = engine.sound().play(kSound);
  checkSpeeds(engine, steps, music, effect, 2.0f);
}

// ---- Volumes

TEST_CASE(audio_volumes) {
  AudioSystem &sound = audio(engine);
  sound.setBusVolume(AudioSystem::Bus::Effects, 0.25f);
  sound.setBusVolume(AudioSystem::Bus::Music, 0.5f);
  sound.setMasterVolume(0.75f);
  CHECK_NEAR(sound.getBusVolume(AudioSystem::Bus::Effects), 0.25f, 1e-4f);
  CHECK_NEAR(sound.getBusVolume(AudioSystem::Bus::Music), 0.5f, 1e-4f);
  CHECK_NEAR(sound.getMasterVolume(), 0.75f, 1e-4f);
  for (float bad : {-1.0f, std::nanf("")}) {
    sound.setMasterVolume(1.0f);
    sound.setMasterVolume(bad);
    CHECK_EQ(sound.getMasterVolume(), 0.0f);
    sound.setBusVolume(AudioSystem::Bus::Effects, 1.0f);
    sound.setBusVolume(AudioSystem::Bus::Effects, bad);
    CHECK_EQ(sound.getBusVolume(AudioSystem::Bus::Effects), 0.0f);
  }
  CHECK_NEAR(sound.getBusVolume(AudioSystem::Bus::Music), 0.5f, 1e-4f); // untouched

  engine.entities().create("Radio").withSound(kSound, true, 0.5f).build();
  GameEntity radio = engine.find("Radio");
  CHECK_EQ(radio.audioVolume(), 0.5f);
  radio.setAudioVolume(-2.0f);
  CHECK_EQ(radio.audioVolume(), 0.0f);
  radio.setAudioPitch(-2.0f);
  CHECK(radio.audioPitch() > 0.0f);
}

// ---- Sounds attached to entities (AudioSource)

namespace {
GameEntity makeRadio(Engine &engine, const char *path, bool loop) {
  engine.entities().create("Radio").withTransform(glm::vec3(0.0f)).withSound(path, loop).build();
  return engine.find("Radio");
}

uint64_t radioCursor(Engine &engine, GameEntity radio) {
  const AudioSource *source = engine.tryGet<AudioSource>(radio.id());
  return source ? audio(engine).voiceCursor(source->voice) : 0;
}
} // namespace

TEST_CASE(audio_source_ends_and_plays_again) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, "sounds/laser.wav", false);
  CHECK(radio.isAudioPlaying());
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  steps.until([=] { return !radio.isAudioPlaying(); }, "it ends", kFrames);
  steps.step(2, [=]() mutable {
    CHECK(!radio.isAudioPlaying());
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1)); // kept, ready to play again
    radio.setAudioPitch(0.05f);                        // 180 ms become seconds, so a slow frame cannot miss it
    radio.playAudio();
  });
  steps.step(2, [=] { CHECK(radio.isAudioPlaying()); }); // not ended at once by where it was
  waitMs(steps, 100);
  steps.step(0, [=]() mutable {
    CHECK(radioCursor(*game, radio) > 0);
    CHECK(radio.isAudioPlaying());
    radio.setAudioPitch(1.0f);
  });
  steps.until([=] { return !radio.isAudioPlaying(); }, "it ends again", kFrames);
}

// Asked to play again the moment it ends, over and over: none is lost
TEST_CASE(audio_source_replayed_as_it_ends) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, "sounds/ui_hover.wav", false);
  for (int i = 0; i < 6; ++i) {
    steps.until([=] { return !radio.isAudioPlaying(); }, "it ends", kFrames,
                [=]() mutable {
                  radio.setAudioPitch(0.05f); // too slow to end in the next frames
                  radio.playAudio();
                });
    steps.step(3, [=]() mutable {
      CHECK(radio.isAudioPlaying());
      radio.setAudioPitch(1.0f);
    });
  }
  steps.until([=] { return !radio.isAudioPlaying(); }, "the last one ends", kFrames,
              [=] { CHECK_EQ(audio(*game).getVoiceCount(), size_t(1)); });
}

TEST_CASE(audio_source_loops) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, "sounds/laser.wav", true);
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  waitMs(steps, 600); // over three times its length
  steps.step(0, [=]() mutable {
    CHECK(radio.isAudioPlaying());
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    radio.setAudioLoop(false); // this time around is the last
  });
  steps.until([=] { return !radio.isAudioPlaying(); }, "it ends", kFrames);
}

TEST_CASE(audio_source_pause_resume_and_stop) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, true);
  auto mark = std::make_shared<uint64_t>(0);
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  waitMs(steps, 300); // well into it
  steps.step(0, [=]() mutable { radio.pauseAudio(); });
  steps.step(2, [=] { CHECK(!radio.isAudioPlaying()); });
  waitMs(steps, kSettleMs);
  steps.step(0, [=] { *mark = radioCursor(*game, radio); });
  waitMs(steps, kSpanMs);
  steps.step(0, [=]() mutable {
    CHECK(*mark > 0);
    CHECK_EQ(radioCursor(*game, radio), *mark);
    radio.playAudio(); // continues
    CHECK(radio.isAudioPlaying());
  });
  steps.until([=] { return radioCursor(*game, radio) > *mark; }, "it goes on from there", kFrames);
  steps.step(0, [=]() mutable {
    *mark = radioCursor(*game, radio);
    radio.stopAudio();
    CHECK(!radio.isAudioPlaying());
  });
  waitMs(steps, kSettleMs);
  steps.step(0, [=]() mutable {
    radio.pauseAudio(); // a sound that is not playing is not held: the next play starts it over
    radio.playAudio();
  });
  steps.until([=] { return radioCursor(*game, radio) > 0 && radioCursor(*game, radio) < *mark; }, "it starts over",
              kFrames);
}

// Started over while it plays: the sound goes back to its beginning, and the one that faded out is gone
TEST_CASE(audio_source_started_over_while_playing) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, true);
  auto mark = std::make_shared<uint64_t>(0);
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  waitMs(steps, 300);
  steps.step(0, [=]() mutable {
    *mark = radioCursor(*game, radio);
    radio.playAudio();
  });
  steps.step(1, [=] {
    CHECK(radio.isAudioPlaying());
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1)); // the one fading out is no longer a voice
  });
  steps.until([=] { return radioCursor(*game, radio) > 0 && radioCursor(*game, radio) < *mark; }, "it starts over",
              kFrames);
}

// Paused and resumed faster than the fade takes, over and over: it ends up playing, not stuck silent
TEST_CASE(audio_source_toggled_quickly) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, true);
  auto mark = std::make_shared<uint64_t>(0);
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  for (int i = 0; i < 10; ++i) {
    steps.step(1, [=]() mutable { radio.pauseAudio(); });
    steps.step(1, [=]() mutable { radio.playAudio(); });
    steps.step(1, [=] { game->setToggle(Toggle::Paused, true); });
    steps.step(1, [=] { game->setToggle(Toggle::Paused, false); });
  }
  waitMs(steps, kSettleMs); // past the last scheduled stop
  steps.step(0, [=] {
    CHECK(radio.isAudioPlaying());
    CHECK(audio(*game).isBusRunning(AudioSystem::Bus::Effects));
    *mark = radioCursor(*game, radio);
  });
  steps.until([=] { return radioCursor(*game, radio) > *mark; }, "it goes on", kFrames);
}

TEST_CASE(audio_source_changes_file) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, true);
  auto first = std::make_shared<uint32_t>(0);
  steps.until([=] { return radioCursor(*game, radio) > 0; }, "it plays", kFrames);
  steps.step(0, [=] {
    AudioSource &source = game->get<AudioSource>(radio.id());
    *first = source.voice;
    // It belongs to the entity: the one-shot calls leave it alone
    game->sound().stop(source.voice);
    CHECK(!game->sound().isPlaying(source.voice));
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    source.path = "sounds/explosion.wav";
  });
  steps.step(2, [=] {
    AudioSource &source = game->get<AudioSource>(radio.id());
    CHECK(source.voice != 0 && source.voice != *first);
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    source.path.clear();
  });
  steps.step(2, [=] { CHECK_EQ(audio(*game).getVoiceCount(), size_t(0)); });
}

// The voice goes with its source, however it goes; a copy of a source gets a voice of its own
TEST_CASE(audio_source_voice_lives_with_its_entity) {
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, true);
  auto copy = std::make_shared<Entity>(-1);
  steps.step(2, [=] {
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    *copy = game->entities().create("Copy").withComponent<AudioSource>(game->get<AudioSource>(radio.id())).build();
  });
  steps.step(2, [=] {
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(2));
    CHECK(game->get<AudioSource>(*copy).voice != game->get<AudioSource>(radio.id()).voice);
    game->removeComponent<AudioSource>(radio.id());
  });
  steps.step(2, [=] {
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
    CHECK(radioCursor(*game, radio) == 0);
    game->entity(*copy).destroy();
  });
  steps.step(2, [=] { CHECK_EQ(audio(*game).getVoiceCount(), size_t(0)); });
}

TEST_CASE(audio_source_survives_a_scene_file) {
  const std::string path = testing::tempDir("audio_scene") + "/scene.json";
  Engine *game = &engine;
  GameEntity radio = makeRadio(engine, kSound, false);
  AudioSource &source = engine.get<AudioSource>(radio.id());
  source.volume = 0.25f;
  source.pitch = 1.5f;
  source.spatial = false;
  source.minDistance = 3.0f;
  source.maxDistance = 30.0f;
  source.rolloff = 0.5f;
  auto voice = std::make_shared<uint32_t>(0);
  steps.step(2, [=] {
    *voice = game->get<AudioSource>(radio.id()).voice;
    CHECK(*voice != 0);
    CHECK(testing::saveWholeScene(*game, path));
    game->loadScene(path);
  });
  steps.until([=] { return !game->isLoadingScene(); }, "the scene loads", 300);
  steps.step(2, [=] {
    const AudioSource *loaded = game->tryGet<AudioSource>(game->find("Radio").id());
    CHECK(loaded != nullptr);
    if (!loaded)
      return;
    CHECK_EQ(loaded->path, std::string(kSound));
    CHECK_EQ(loaded->volume, 0.25f);
    CHECK_EQ(loaded->pitch, 1.5f);
    CHECK(!loaded->loop && !loaded->spatial && loaded->playing);
    CHECK_EQ(loaded->minDistance, 3.0f);
    CHECK_EQ(loaded->maxDistance, 30.0f);
    CHECK_EQ(loaded->rolloff, 0.5f);
    // The old scene's sound stopped with it; this one plays its own
    CHECK(loaded->voice != 0 && loaded->voice != *voice);
    CHECK_EQ(audio(*game).getVoiceCount(), size_t(1));
  });
}
