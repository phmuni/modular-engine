// Lua bindings: the save (saved data) and settings (the player's options) tables.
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
#include "engine/gameProgress.h"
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

void LuaBindings::bindSettings() {
  // save: progress and settings that stay between runs (see SaveData); values are numbers, strings, booleans or
  // tables of those, nested
  sol::table save = lua.create_named_table("save");
  save.set_function("set", [this](const std::string &key, sol::object value) {
    nlohmann::json json;
    if (!luaToJson(value, json)) {
      report("save.set", "save.set(\"" + key + "\"): only numbers, strings, booleans and tables of those can be saved");
      return;
    }
    engine.save().values().setJson(key, json);
  });
  save.set_function("get", [this](const std::string &key, sol::object fallback) {
    const nlohmann::json json = engine.save().values().getJson(key);
    return json.is_null() ? fallback : jsonToLua(lua, json);
  });
  save.set_function("has", [this](const std::string &key) { return engine.save().values().has(key); });
  save.set_function("remove", [this](const std::string &key) { engine.save().values().remove(key); });
  save.set_function("write", [this]() { return engine.save().write(); });

  // Save slots (see GameProgress): one playthrough each
  save.set_function("useSlot", [this](int slot) { return engine.save().useSlot(slot); });
  save.set_function("slot", [this]() -> sol::object {
    const int slot = engine.save().slots().slot();
    return slot < 1 ? sol::object(sol::lua_nil) : sol::make_object(lua, slot);
  });
  save.set_function("slots", [this]() {
    sol::table list = lua.create_table();
    for (const SaveSlotInfo &info : engine.save().slots().slots())
      list.add(lua.create_table_with("slot", info.slot, "scene", info.scene, "savedAt", info.savedAt, "playTime",
                                     info.playTime));
    return list;
  });
  save.set_function("deleteSlot", [this](int slot) { return engine.save().slots().deleteSlot(slot); });
  save.set_function("setSlotValue", [this](const std::string &key, sol::object value) {
    nlohmann::json json;
    if (value.get_type() != sol::type::lua_nil && !luaToJson(value, json)) {
      report("save.setSlotValue",
             "save.setSlotValue(\"" + key + "\"): only numbers, strings, booleans and tables of those can be saved");
      return;
    }
    engine.save().slots().set(key, json); // nil forgets it
  });
  save.set_function("slotValue", [this](const std::string &key, sol::object fallback) {
    const nlohmann::json json = engine.save().slots().get(key);
    return json.is_null() ? fallback : jsonToLua(lua, json);
  });
  save.set_function("respawn", [this]() { engine.save().slots().respawn(); });
  save.set_function("playTime", [this]() { return engine.save().slots().playTime(); });
  save.set_function("setAutosave", [this](bool enabled) { engine.save().setAutosave(enabled); });
  save.set_function("autosave", [this]() { return engine.save().autosave(); });

  // settings: the player's options (see engine/playerSettings.h); a name that is not one is reported
  sol::table settings = lua.create_named_table("settings");
  settings.set_function("names", [this]() { return sol::as_table(engine.settings().names()); });
  settings.set_function("has", [this](const std::string &name) { return engine.settings().has(name); });
  settings.set_function("get", [this](const std::string &name) -> sol::object {
    if (!knownSetting("settings.get", name))
      return sol::lua_nil;
    return valueToLua(engine.settings().get(name));
  });
  settings.set_function("set", [this](const std::string &name, sol::object value) {
    if (!knownSetting("settings.set", name))
      return false;
    const std::optional<PlayerSettings::Value> converted = luaToValue(value);
    if (!converted) {
      report("settings.set", "settings.set(\"" + name + "\"): the value is a number, a boolean or a string");
      return false;
    }
    return engine.settings().set(name, *converted);
  });
  settings.set_function("step", [this](const std::string &name, Optional<int> direction) {
    return knownSetting("settings.step", name) && engine.settings().step(name, direction.value_or(1));
  });
  settings.set_function("choices",
                        [this](const std::string &name) { return sol::as_table(engine.settings().choices(name)); });
  settings.set_function("label", [this](const std::string &name) {
    return knownSetting("settings.label", name) ? engine.settings().label(name) : std::string();
  });
  settings.set_function("enabled", [this](const std::string &name) { return engine.settings().enabled(name); });
  settings.set_function("kind", [this](const std::string &name) {
    switch (engine.settings().kind(name)) {
    case PlayerSettings::Kind::Number:
      return "number";
    case PlayerSettings::Kind::Choice:
      return "choice";
    default:
      return "bool";
    }
  });
  settings.set_function("range", [this](const std::string &name) {
    const PlayerSettings::Range range = engine.settings().range(name);
    return std::make_tuple(range.min, range.max, range.step);
  });
  // settings.reset("msaa") for one, settings.reset() for all of them
  settings.set_function("reset", [this](Optional<std::string> name) {
    if (!name)
      engine.settings().resetAll();
    else if (knownSetting("settings.reset", *name))
      engine.settings().reset(*name);
  });
}
