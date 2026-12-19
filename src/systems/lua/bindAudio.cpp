// Lua bindings: the sound table (sounds and music).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "systems/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/gameEntity.h"
#include "foundation/core/logger.h"
#include "systems/inputSystem.h"
#include "systems/navigationSystem.h"
#include "systems/physicsSystem.h"
#include "systems/playerSettings.h"
#include "systems/renderSystem.h"
#include "systems/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <optional>
#include <tuple>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindAudio() {
  // sound: play and playAt return a handle (0: nothing played) for stop, setVolume and isPlaying
  sol::table sound = lua.create_named_table("sound");
  sound.set_function("play", [this](const std::string &path, sol::optional<float> volume, sol::optional<float> pitch) {
    return engine.playSound(path, volume.value_or(1.0f), pitch.value_or(1.0f));
  });
  sound.set_function("playAt", [this](const std::string &path, const glm::vec3 &position, sol::optional<float> volume,
                                      sol::optional<float> pitch, sol::optional<sol::object> options) {
    bool occlusion = true;
    if (options && options->valid() && options->get_type() != sol::type::lua_nil) {
      if (options->get_type() != sol::type::table)
        throw std::runtime_error("sound.playAt: options must be a table");
      const sol::table table = options->as<sol::table>();
      const sol::object field = table["occlusion"];
      if (field.valid() && field.get_type() != sol::type::lua_nil) {
        if (field.get_type() != sol::type::boolean)
          throw std::runtime_error("sound.playAt: occlusion must be a boolean");
        occlusion = field.as<bool>();
      }
    }
    return engine.playSoundAt(path, position, volume.value_or(1.0f), pitch.value_or(1.0f), occlusion);
  });
  sound.set_function("stop", [this](uint32_t handle) { engine.stopSound(handle); });
  sound.set_function("setVolume", [this](uint32_t handle, float volume) { engine.setSoundVolume(handle, volume); });
  sound.set_function("isPlaying", [this](uint32_t handle) { return engine.isSoundPlaying(handle); });
  sound.set_function("preload", [this](const std::string &path) { engine.preloadSound(path); });
  // music returns a handle like play does (0: nothing plays); the others take it to leave newer music alone, or
  // none for the music playing now
  sound.set_function("music", [this](const std::string &path, sol::optional<float> volume, sol::optional<bool> loop) {
    return ownership().playMusic(path, volume.value_or(1.0f), loop.value_or(true));
  });
  // The music stack (see Engine::pushMusic): sound.pushMusic("boss.wav", { volume = 0.8, priority = 10, fade = 2 })
  // returns a handle; sound.popMusic(handle) brings the track below back. Like sound.music, what an entity script
  // pushes is popped when the entity goes.
  sound.set_function("pushMusic", [this](const std::string &path, sol::optional<sol::table> table) {
    MusicOptions options;
    if (table) {
      options.volume = table->get_or("volume", options.volume);
      options.loop = table->get_or("loop", options.loop);
      options.priority = table->get_or("priority", options.priority);
      if (sol::optional<float> fade = (*table)["fade"])
        options.fade = *fade;
    }
    return ownership().pushMusic(path, options);
  });
  sound.set_function("popMusic", [this](uint32_t handle, sol::optional<float> fade) {
    engine.popMusic(handle, fade ? std::optional<float>(*fade) : std::nullopt);
  });
  sound.set_function("currentMusic", [this]() { return engine.currentMusic(); });
  // The stack, bottom first: a list of { handle, priority, base, gain, playing, leaving, cursor, volume }
  sound.set_function("musicStack", [this](sol::this_state state) {
    sol::state_view view(state);
    sol::table list = view.create_table();
    for (const MusicState &track : engine.musicStack())
      list.add(view.create_table_with("handle", track.handle, "priority", track.priority, "base", track.base, "gain",
                                      track.gain, "playing", track.playing, "leaving", track.leaving, "cursor",
                                      static_cast<double>(track.cursor), "volume", track.volume));
    return list;
  });
  sound.set_function("stopMusic", [this](sol::optional<uint32_t> handle) { engine.stopMusic(handle.value_or(0)); });
  sound.set_function("setMusicVolume", [this](float volume, sol::optional<uint32_t> handle) {
    engine.setMusicVolume(volume, handle.value_or(0));
  });
  sound.set_function("isMusicPlaying", [this](sol::optional<uint32_t> handle) {
    return engine.isMusicPlaying(handle.value_or(0));
  });
  sound.set_function("setMusicPausesWithGame", [this](bool enabled) { engine.setMusicPausesWithGame(enabled); });
  sound.set_function("musicPausesWithGame", [this]() { return engine.musicPausesWithGame(); });
  sound.set_function("setOcclusion", [this](bool enabled) { engine.setAudioOcclusion(enabled); });
  sound.set_function("occlusion", [this]() { return engine.audioOcclusion(); });
  sound.set_function("setOcclusionLayers", [this](const sol::object &value) {
    if (!value.valid() || value.get_type() != sol::type::table)
      throw std::runtime_error("sound.setOcclusionLayers: expected a list of layer names");
    std::vector<std::string> layers;
    for (const auto &entry : value.as<sol::table>()) {
      if (entry.second.get_type() != sol::type::string)
        throw std::runtime_error("sound.setOcclusionLayers: layer names must be strings");
      layers.push_back(entry.second.as<std::string>());
    }
    std::vector<std::string> unknown;
    const uint32_t mask = engine.layers().maskOf(layers, &unknown);
    if (!unknown.empty())
      throw std::runtime_error("sound.setOcclusionLayers: \"" + unknown.front() + "\" is not a collision layer");
    engine.setAudioOcclusionLayers(mask);
  });
  sound.set_function("reverb", [this](sol::this_state state) {
    sol::state_view view(state);
    const AudioSystem::Reverb reverb = engine.audioReverb();
    sol::table mix = view.create_table();
    mix["wet"] = reverb.wet;
    mix["roomSize"] = reverb.roomSize;
    mix["damping"] = reverb.damping;
    mix["width"] = reverb.width;
    return mix;
  });
  sound.set_function("occlusionLayers", [this](sol::this_state state) {
    sol::state_view view(state);
    sol::table list = view.create_table();
    const uint32_t mask = engine.audioOcclusionLayers();
    const CollisionLayers &layers = engine.layers();
    for (int i = 0; i < layers.count(); ++i)
      if (((mask >> i) & 1u) != 0)
        list.add(layers.name(i));
    return list;
  });
}
