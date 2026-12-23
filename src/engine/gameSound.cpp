// The game API for sound: see gameSound.h.

#include "engine/gameSound.h"

#include "engine/engine.h"
#include <string>

AudioSystem &GameSound::audio() const { return m_engine.getSystemManager().getSystem<AudioSystem>(); }

void GameSound::preload(std::string_view path) { audio().preload(std::string(path)); }

uint32_t GameSound::play(std::string_view path, float volume, float pitch) {
  return audio().playOneShot(std::string(path), std::nullopt, volume, pitch);
}

uint32_t GameSound::playAt(std::string_view path, glm::vec3 position, float volume, float pitch, bool occlusion) {
  return audio().playOneShot(std::string(path), position, volume, pitch, occlusion);
}

void GameSound::stop(uint32_t sound) { audio().stopVoice(sound); }
void GameSound::setVolume(uint32_t sound, float volume) { audio().setVoiceVolume(sound, volume); }

bool GameSound::isPlaying(uint32_t sound) { return audio().isVoicePlaying(sound); }
void GameSound::setMusicVolume(float volume, uint32_t music) { audio().setMusicVolume(volume, music); }

uint32_t GameSound::playMusic(std::string_view path, float volume, bool loop) {
  return audio().playMusic(std::string(path), volume, loop);
}

uint32_t GameSound::pushMusic(std::string_view path, const MusicOptions &options) {
  return audio().pushMusic(std::string(path), options);
}

void GameSound::popMusic(uint32_t music, std::optional<float> fade) { audio().popMusic(music, fade); }

uint32_t GameSound::currentMusic() { return audio().currentMusic(); }
std::vector<MusicState> GameSound::musicStack() { return audio().musicStack(); }
void GameSound::setMusicPausesWithGame(bool enabled) { audio().setMusicPausesWithGame(enabled); }

bool GameSound::musicPausesWithGame() const { return audio().musicPausesWithGame(); }
void GameSound::setOcclusion(bool enabled) { audio().setOcclusion(enabled); }
bool GameSound::occlusion() const { return audio().occlusion(); }
void GameSound::setOcclusionLayers(uint32_t mask) { audio().setOcclusionLayers(mask); }

uint32_t GameSound::occlusionLayers() const { return audio().occlusionLayers(); }
AudioSystem::Reverb GameSound::reverb() const { return audio().reverb(); }
bool GameSound::isMusicPlaying(uint32_t music) { return audio().isMusicPlaying(music); }
void GameSound::stopMusic(uint32_t music) { audio().stopMusic(music); }
