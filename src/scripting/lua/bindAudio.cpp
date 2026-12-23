// Lua bindings: the sound table (sounds and music).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/lua/luaBindings.h"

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
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/inputSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindAudio() {
  // sound: play and playAt return a handle (0: nothing played) for stop, setVolume and isPlaying
  sol::table sound = lua.create_named_table("sound");
  sound.set_function("play", [this](const std::string &path, Optional<float> volume, Optional<float> pitch) {
    return engine.sound().play(path, volume.value_or(1.0f), pitch.value_or(1.0f));
  });
  sound.set_function("playAt", [this](const std::string &path, const glm::vec3 &position, Optional<float> volume,
                                      Optional<float> pitch, sol::optional<sol::object> options) {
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
    return engine.sound().playAt(path, position, volume.value_or(1.0f), pitch.value_or(1.0f), occlusion);
  });
  sound.set_function("stop", [this](uint32_t handle) { engine.sound().stop(handle); });
  sound.set_function("setVolume", [this](uint32_t handle, float volume) { engine.sound().setVolume(handle, volume); });
  sound.set_function("isPlaying", [this](uint32_t handle) { return engine.sound().isPlaying(handle); });
  sound.set_function("preload", [this](const std::string &path) { engine.sound().preload(path); });
  // music returns a handle like play does (0: nothing plays); the others take it to leave newer music alone, or
  // none for the music playing now
  sound.set_function("music", [this](const std::string &path, Optional<float> volume, Optional<bool> loop) {
    return ownership().playMusic(path, volume.value_or(1.0f), loop.value_or(true));
  });
  // The music stack (see GameSound::pushMusic): sound.pushMusic("boss.wav", { volume = 0.8, priority = 10, fade = 2 })
  // returns a handle; sound.popMusic(handle) brings the track below back. Like sound.music, what an entity script
  // pushes is popped when the entity goes.
  sound.set_function("pushMusic", [this](const std::string &path, Optional<sol::table> table) {
    MusicOptions options;
    if (table) {
      options.volume = fieldOr(*table, "volume", options.volume);
      options.loop = fieldOr(*table, "loop", options.loop);
      options.priority = fieldOr(*table, "priority", options.priority);
      if (sol::optional<float> fade = optionalField<float>(*table, "fade"))
        options.fade = *fade;
    }
    return ownership().pushMusic(path, options);
  });
  sound.set_function("popMusic", [this](uint32_t handle, Optional<float> fade) {
    engine.sound().popMusic(handle, fade ? std::optional<float>(*fade) : std::nullopt);
  });
  sound.set_function("currentMusic", [this]() { return engine.sound().currentMusic(); });
  // The stack, bottom first: a list of { handle, priority, base, gain, playing, leaving, cursor, volume }
  sound.set_function("musicStack", [this](sol::this_state state) {
    sol::state_view view(state);
    sol::table list = view.create_table();
    for (const MusicState &track : engine.sound().musicStack())
      list.add(view.create_table_with("handle", track.handle, "priority", track.priority, "base", track.base, "gain",
                                      track.gain, "playing", track.playing, "leaving", track.leaving, "cursor",
                                      static_cast<double>(track.cursor), "volume", track.volume));
    return list;
  });
  sound.set_function("stopMusic", [this](Optional<uint32_t> handle) { engine.sound().stopMusic(handle.value_or(0)); });
  sound.set_function("setMusicVolume", [this](float volume, Optional<uint32_t> handle) {
    engine.sound().setMusicVolume(volume, handle.value_or(0));
  });
  sound.set_function("isMusicPlaying",
                     [this](Optional<uint32_t> handle) { return engine.sound().isMusicPlaying(handle.value_or(0)); });
  sound.set_function("setMusicPausesWithGame",
                     [this](bool enabled) { engine.sound().setMusicPausesWithGame(enabled); });
  sound.set_function("musicPausesWithGame", [this]() { return engine.sound().musicPausesWithGame(); });
  sound.set_function("setOcclusion", [this](bool enabled) { engine.sound().setOcclusion(enabled); });
  sound.set_function("occlusion", [this]() { return engine.sound().occlusion(); });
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
    const uint32_t mask = engine.physics().layers().maskOf(layers, &unknown);
    if (!unknown.empty())
      throw std::runtime_error("sound.setOcclusionLayers: \"" + unknown.front() + "\" is not a collision layer");
    engine.sound().setOcclusionLayers(mask);
  });
  sound.set_function("reverb", [this](sol::this_state state) {
    sol::state_view view(state);
    const AudioSystem::Reverb reverb = engine.sound().reverb();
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
    const uint32_t mask = engine.sound().occlusionLayers();
    const CollisionLayers &layers = engine.physics().layers();
    for (int i = 0; i < layers.count(); ++i)
      if (((mask >> i) & 1u) != 0)
        list.add(layers.name(i));
    return list;
  });
}
