#pragma once
// The Lua bindings, private to ScriptSystem: the API scripts see, one file per area (bindEntity.cpp, bindEngine.cpp,
// bindGame.cpp, bindInput.cpp, bindPhysics.cpp, bindAudio.cpp, bindSettings.cpp, bindUi.cpp, bindMath.cpp), with what
// several of them share in bindHelpers.cpp.
//
// The rule for the bindings: a binding only converts types (Lua table <-> struct, nil <-> optional or empty handle,
// Lua function <-> std::function, entity <-> GameEntity) and calls the C++ game API (GameEntity, GameUI, GameCamera,
// GameTime, Engine and the systems). Behavior lives in C++, where C++ games reach it too, so the two languages cannot
// drift apart. An optional argument is an Optional<T>, and an option table is read with optionalField and fieldOr
// (luaOptional.h): a value of the wrong type is an error. tools/check_api_parity.py checks that every public method of
// the facade classes is bound here, and tools/check_lua_api.py that every binding is described for the editor in
// templates/common/lua/types/engine.lua.

#include "components/cameraRig.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/gameTween.h"
#include "engine/playerSettings.h"
#include "scripting/lua/luaOptional.h"
#include "scripting/scriptOwnership.h"
#include "systems/physics/collisionSystem.h"
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <sol/sol.hpp>
#include <string>

// What Lua holds for one of an entity's components (entity.transform, entity.light, entity.particles): the entity and a
// way to look the component up, done at every use, never a pointer into the component's storage. A script that keeps
// one in a variable past the entity's death, or the component's removal, gets an error that says so; a pointer would be
// a freed slot, or another component's. (Entity numbers are never reused, so a stale handle cannot reach another
// entity.)
template <typename T> struct ComponentRef {
  GameEntity entity;
  T *(*find)(const GameEntity &) = nullptr;
  const char *name = "";

  T &get() const {
    T *component = find ? find(entity) : nullptr;
    if (!component)
      throw sol::error(std::string("the entity's ") + name + " is gone");
    return *component;
  }
};

// What the bindings need from the script system itself: its error reports, the Lua objects of entities, the
// coroutines and who owns what a script opens. ScriptSystem implements it.
class LuaHost {
public:
  virtual ~LuaHost() = default;
  virtual void report(const std::string &path, const std::string &message) = 0;
  virtual sol::object entityObject(const GameEntity &entity) = 0;
  virtual sol::table &fieldsOf(Entity entity) = 0;
  virtual int startRoutine(const sol::protected_function &function, Entity owner, const char *where) = 0;
  virtual void stopRoutine(int id) = 0;
  // Which entity script is running, for what a script opens to belong to it (see scriptOwnership.h)
  virtual ScriptOwnership &ownership() = 0;
};

// Saved values (save.*, entity:setState) are JSON: numbers, strings, booleans and tables of those (a table of 1..n is
// an array, any other an object with string keys). luaToJson returns false for anything else (functions, userdata,
// mixed keys, tables nested too deep). In bindHelpers.cpp.
bool luaToJson(const sol::object &value, nlohmann::json &out, int depth = 0);
sol::object jsonToLua(sol::state_view lua, const nlohmann::json &value);

class LuaBindings {
public:
  LuaBindings(Engine &engine, sol::state &lua, LuaHost &host) : engine(engine), lua(lua), host(host) {}

  // Registers everything, usertypes before the functions that use them
  void bindAll() {
    bindMath();
    bindEntity();
    bindEngine();
    bindGame();
    bindInput();
    bindPhysics();
    bindAudio();
    bindSettings();
    bindUi();
  }

private:
  Engine &engine;
  sol::state &lua;
  LuaHost &host;

  // The script system's, under the names the bindings use
  void report(const std::string &path, const std::string &message) { host.report(path, message); }
  sol::object entityObject(const GameEntity &entity) { return host.entityObject(entity); }
  sol::table &fieldsOf(Entity entity) { return host.fieldsOf(entity); }
  int startRoutine(const sol::protected_function &function, Entity owner, const char *where) {
    return host.startRoutine(function, owner, where);
  }
  void stopRoutine(int id) { host.stopRoutine(id); }
  ScriptOwnership &ownership() { return host.ownership(); }

  void bindMath();     // bindMath.cpp: vec3, Transform, Light
  void bindEntity();   // bindEntity.cpp: Entity
  void bindEngine();   // bindEngine.cpp: print, wait, engine
  void bindGame();     // bindGame.cpp: camera, time, tween
  void bindInput();    // bindInput.cpp: input
  void bindPhysics();  // bindPhysics.cpp: physics, nav
  void bindAudio();    // bindAudio.cpp: sound
  void bindSettings(); // bindSettings.cpp: save, settings
  void bindUi();       // bindUi.cpp: ui

  // Shared conversions and checks, in bindHelpers.cpp
  bool knownSetting(const char *where, const std::string &name);
  sol::object valueToLua(const PlayerSettings::Value &value);
  static std::optional<PlayerSettings::Value> luaToValue(const sol::object &value);
  std::function<void()> callback(sol::protected_function handler, std::string where);
  // Runs `body` as the entity script that handed the callback over (not at all once that entity is gone)
  template <typename Body> void asOwner(Entity owner, Body &&body) {
    if (owner != -1 && !engine.entity(owner).valid())
      return;
    ScriptOwnership::Scope scope(ownership(), owner);
    body();
  }
  static std::optional<glm::vec3> vectorField(const sol::table &table, const char *key);
  EntityDesc entityDesc(const sol::optional<sol::table> &options);
  HitboxOptions hitboxOptions(const sol::optional<sol::table> &options);
  RagdollSettings ragdollSettings(const sol::table &table);
  Hurtboxes hurtboxes(const sol::table &table);
  SpringBones springBones(const sol::table &table);
  uint32_t layerMaskOf(const sol::table &names);
  QueryOptions queryOptions(const sol::optional<sol::table> &options);
  sol::table hitTable(const RayHit &hit);
  sol::table hitList(const std::vector<RayHit> &hits);
  sol::table entityList(const std::vector<Entity> &entities);
  void requireLayer(const char *function, const std::string &name);
  static Ease easeNamed(const std::string &name);
  static TweenProperty tweenProperty(const std::string &name);
  static CameraRig cameraRigOptions(const sol::optional<sol::table> &options);
};
