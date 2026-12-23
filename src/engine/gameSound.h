#pragma once
// The game API for sound: effects, the music stack, and what walls and reverb zones do to them. Lua's `sound` table is
// this class (see scripting/lua), reached from C++ as engine.sound(). A sound that belongs to an entity is its
// AudioSource component instead (GameEntity::playAudio).
//
// WAV, MP3 and FLAC. Effects pause with the game (the pause menu, the editor's freeze) and follow the time scale. Music
// pauses with them too (setMusicPausesWithGame(false) keeps it playing through the pause menu) and ignores the time
// scale.

#include "systems/audio/audioSystem.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <string_view>
#include <vector>

class Engine;

class GameSound {
public:
  explicit GameSound(Engine &engine) : m_engine(engine) {}

  // Audio (WAV, MP3, FLAC). Effects pause with the game (the pause menu, the editor's freeze) and follow the time
  // scale. Music pauses with them too (setMusicPausesWithGame(false) keeps it playing through the pause menu) and
  // ignores the time scale.
  // Decodes a sound in the background, so its first play does not wait for the file
  void preload(std::string_view path);

  // Fire-and-forget effect, heard the same anywhere
  // The effect calls return a handle (0: nothing played) to stop or quiet it while it plays; one that ended is
  // simply not found by these.
  uint32_t play(std::string_view path, float volume = 1.0f, float pitch = 1.0f);

  // Fire-and-forget effect placed in the world, panned and faded relative to the camera
  uint32_t playAt(std::string_view path, glm::vec3 position, float volume = 1.0f, float pitch = 1.0f,
                  bool occlusion = true);
  void stop(uint32_t sound);
  void setVolume(uint32_t sound, float volume);
  bool isPlaying(uint32_t sound);

  // Streams from disk, replacing the music already playing; returns a handle (0: nothing plays) like the effects do.
  // The calls below take it to leave newer music alone; without one (0) they mean the music playing now.
  uint32_t playMusic(std::string_view path, float volume = 1.0f, bool loop = true);

  // Music is a stack (see AudioSystem): playMusic is its base track; pushMusic adds a track over it, and the one with
  // the highest priority (the newest of equals) is audible while the others stay paused where they were. A push or a
  // pop crossfades (a second, or options.fade) and the track below resumes from its cursor. One audible track at a
  // time: no layered stems, no bar-synced transitions or stingers. Returns a handle (0: nothing plays).
  uint32_t pushMusic(std::string_view path, const MusicOptions &options = {});

  // Takes the track off the stack with a crossfade (`fade` seconds, else the track's own); stopMusic cuts it instead
  void popMusic(uint32_t music, std::optional<float> fade = std::nullopt);

  // The handle of the audible track (0: none), and the whole stack, bottom first then the tracks fading out
  uint32_t currentMusic();
  std::vector<MusicState> musicStack();
  void stopMusic(uint32_t music = 0);
  void setMusicVolume(float volume, uint32_t music = 0);

  // False once music that does not loop has ended
  bool isMusicPlaying(uint32_t music = 0);

  // Whether music pauses (where it is) with the game's own pause menu and resumes with it. On by default; off lets
  // music play through the pause menu. (The editor's freeze pauses music either way.)
  void setMusicPausesWithGame(bool enabled);
  bool musicPausesWithGame() const;

  // Whether walls muffle spatial sounds (on by default). Off casts no occlusion rays.
  void setOcclusion(bool enabled);
  bool occlusion() const;

  // Collision layers (bitmask, see CollisionLayers::maskOf) whose static and kinematic bodies muffle spatial sounds
  void setOcclusionLayers(uint32_t mask);
  uint32_t occlusionLayers() const;

  // The reverb the sound effects go through now: the ReverbZones around the listener, mixed and smoothed (wet 0: none)
  AudioSystem::Reverb reverb() const;

private:
  AudioSystem &audio() const;

  Engine &m_engine;
};
