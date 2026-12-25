// Lua scripting with sol2: script instances per entity, hot reload, and the API scripts see.
//
// The bindings (the API scripts see) are in lua/, one file per area; the rule they follow is at the top of
// lua/luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/scriptSystem.h"

#include "scripting/lua/luaBindings.h"
#include "scripting/lua/luaModules.h"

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
#include "foundation/developerTools.h"
#include "foundation/logger.h"
#include "scripting/scriptOwnership.h"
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
#include <utility>
#include <variant>
#include <vector>

namespace {
using LuaFiles::displayName;
using LuaFiles::modifiedTime;
} // namespace

struct ScriptSystem::Impl : LuaHost {
  Engine &engine;
  sol::state lua;
  sol::table gameTable; // the shared `game` table

  // A loaded script: its file's functions live in `environment` (falling back to the globals)
  struct Instance {
    std::string path;    // resolved
    std::string written; // Script::path as given, to notice when it changes
    sol::environment environment;
    std::filesystem::file_time_type loadedTime{};
    std::vector<ScriptProperty> properties; // from the file's `properties` table, by name
    bool started = false;
    bool broken = false; // failed to load or run: waits for the file to change
    Entity owner = -1;   // the entity it is the script of; -1 for the game's, the side script and declared-only ones
  };
  std::unordered_map<Entity, Instance> instances;
  // Scripts read only to list their properties for the editor, by resolved path (no entity runs them)
  std::unordered_map<std::string, Instance> declared;
  // What was last put on each entity's `self` for its properties, so only changes are written again
  std::unordered_map<Entity, std::map<std::string, ScriptValue>> appliedProperties;
  Instance gameScript;
  bool hasGameScript = false;
  // A second script beside the game's (the --script option): same globals and `game` table, its own onStart and
  // onUpdate, started after the game script's
  Instance sideScript;
  bool hasSideScript = false;
  std::string gameScriptPath;

  // Each entity's own Lua fields (self.speed = 5), kept apart from its script so reloading keeps them
  std::unordered_map<Entity, sol::table> fields;

  // Coroutines started with engine.run / self:run: Lua threads that `wait` suspends. Each wait is a GameTime timer that
  // resumes the thread, so they follow the time scale and pause, and an error in one is reported like any script's.
  // This is the one thing here that is Lua's own rather than the C++ game API: C++ has no coroutines (use timers).
  struct Routine {
    int id = 0;
    Entity owner = -1;  // an entity's routine ends with it; -1: the game's, which outlives scenes
    sol::thread thread; // keeps the Lua thread alive
    int timer = 0;      // the time.after that resumes it
    bool finished = false;
    std::string where;
    int arguments = 0;      // on the thread, for its function
    bool succeeded = false; // it returned something other than false
    bool raised = false;    // it ended with an error
  };
  std::unordered_map<int, std::shared_ptr<Routine>> routines;
  int nextRoutine = 1;
  // The ones that behavior trees run, until the tree hears how they ended
  std::unordered_map<int, std::shared_ptr<Routine>> actions;

  std::string lastError;
  std::string lastErrorPath;
  float reloadCheck = 0.0f;

  ScriptOwnership owned;
  LuaBindings bindings;
  LuaModules modules{lua, [this](const std::string &path, const std::string &message) { report(path, message); },
                     [this](const std::string &path) {
                       if (lastErrorPath == path)
                         lastError.clear();
                     }};

  explicit Impl(Engine &e) : engine(e), owned(e), bindings(e, lua, *this) {
    lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table, sol::lib::os, sol::lib::io,
                       sol::lib::coroutine, sol::lib::utf8, sol::lib::package);
    // require("enemies") finds assets/scripts/enemies.lua, and any module by its path in assets/ (see LuaModules)
    const std::string scripts = EngineConfig::resolvePath("../assets/scripts");
    lua["package"]["path"] = scripts + "/?.lua;" + scripts + "/?/init.lua";
    modules.addSearcher();
    gameTable = lua.create_named_table("game");
    bindings.bindAll();
  }

  // --- Errors ---------------------------------------------------------------------------------------------------

  void report(const std::string &path, const std::string &message) override {
    lastError = message;
    lastErrorPath = path;
    LOG_E("[Script] %s", message.c_str());
  }

  ScriptOwnership &ownership() override { return owned; }

  // Runs a script function if the script defines it; false (and reported) if it raised an error. What the function
  // opens belongs to the instance's entity.
  template <typename... Args> bool call(Instance &instance, const char *name, Args &&...args) {
    if (instance.broken)
      return false;
    ScriptOwnership::Scope scope(owned, instance.owner);
    sol::object function = instance.environment.raw_get<sol::object>(name);
    if (!function.is<sol::protected_function>())
      return true;
    sol::protected_function_result result = function.as<sol::protected_function>()(std::forward<Args>(args)...);
    if (result.valid())
      return true;
    const sol::error error = result;
    report(instance.path, error.what());
    instance.broken = true;
    return false;
  }

  // --- Loading --------------------------------------------------------------------------------------------------

  bool load(Instance &instance) {
    instance.loadedTime = modifiedTime(instance.path);
    if (!PathUtils::exists(instance.path)) {
      report(instance.path, displayName(instance.path) + ": file not found");
      instance.broken = true;
      return false;
    }
    ScriptOwnership::Scope scope(owned, instance.owner); // its top level may open things too
    if (!instance.environment.valid())
      instance.environment = sol::environment(lua, sol::create, lua.globals());
    // Read here rather than by Lua, to name it by its short path in error messages ("scripts/coin.lua:12: ...")
    std::ifstream file(instance.path, std::ios::binary);
    const std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    sol::load_result chunk = lua.load(source, "@" + displayName(instance.path));
    if (!chunk.valid()) {
      const sol::error error = chunk;
      report(instance.path, error.what());
      instance.broken = true;
      return false;
    }
    sol::protected_function body = chunk;
    sol::set_environment(instance.environment, body);
    // The environment outlives a reload: a `properties` table the file no longer has must not linger
    instance.environment.raw_set("properties", sol::lua_nil);
    sol::protected_function_result result = body();
    if (!result.valid()) {
      const sol::error error = result;
      report(instance.path, error.what());
      instance.broken = true;
      return false;
    }
    instance.broken = false;
    readProperties(instance);
    if (lastErrorPath == instance.path)
      lastError.clear(); // this file is fine again
    return true;
  }

  // The file's `properties = { speed = 6, ... }`: numbers, booleans, strings and vec3s; other values are ignored
  void readProperties(Instance &instance) {
    instance.properties.clear();
    const sol::object table = instance.environment.raw_get<sol::object>("properties");
    if (!table.is<sol::table>())
      return;
    for (const auto &[key, value] : table.as<sol::table>()) {
      if (key.get_type() != sol::type::string)
        continue;
      ScriptProperty property{key.as<std::string>(), {}};
      if (value.get_type() == sol::type::boolean)
        property.value = value.as<bool>();
      else if (value.get_type() == sol::type::number)
        property.value = value.as<float>();
      else if (value.get_type() == sol::type::string)
        property.value = value.as<std::string>();
      else if (value.is<glm::vec3>())
        property.value = value.as<glm::vec3>();
      else
        continue;
      instance.properties.push_back(std::move(property));
    }
    // Lua tables have no order; by name is at least stable
    std::sort(instance.properties.begin(), instance.properties.end(),
              [](const ScriptProperty &a, const ScriptProperty &b) { return a.name < b.name; });
  }

  // Puts the properties on the entity's `self`: its own value where it has one of the right kind, else the script's.
  // Only what differs from last time is written, so a script that changes self.speed keeps its value, while editing
  // it in the inspector (or the default in the file) takes effect at once.
  void applyProperties(Entity entity, const Instance &instance) {
    const Script *script = engine.tryGet<Script>(entity);
    std::map<std::string, ScriptValue> &applied = appliedProperties[entity];
    for (const ScriptProperty &property : instance.properties) {
      const ScriptValue *value = &property.value;
      if (script) {
        auto own = script->properties.find(property.name);
        if (own != script->properties.end() && own->second.index() == property.value.index())
          value = &own->second;
      }
      auto last = applied.find(property.name);
      if (last != applied.end() && last->second == *value)
        continue;
      applied[property.name] = *value;
      fieldsOf(entity)[property.name] = std::visit([&](const auto &v) { return sol::make_object(lua, v); }, *value);
    }
  }

  // The entity's script as it runs, or else read only to see what it declares; null when it is missing or broken
  Instance *declaredBy(Entity entity) {
    const Script *script = engine.tryGet<Script>(entity);
    if (!script || script->path.empty())
      return nullptr;
    auto running = instances.find(entity);
    if (running != instances.end() && running->second.written == script->path && !running->second.broken)
      return &running->second;
    const std::string path = EngineConfig::resolveAsset(script->path);
    if (!PathUtils::exists(path))
      return nullptr;
    Instance &instance = declared[path];
    if (instance.path.empty() || modifiedTime(path) != instance.loadedTime) {
      instance.path = path;
      load(instance);
    }
    return instance.broken ? nullptr : &instance;
  }

  std::vector<ScriptProperty> propertiesOf(Entity entity) {
    const Instance *instance = declaredBy(entity);
    return instance ? instance->properties : std::vector<ScriptProperty>{};
  }

  std::vector<std::string> behaviorFunctions(Entity entity) {
    std::vector<std::string> names;
    const Instance *instance = declaredBy(entity);
    const sol::object table = instance ? instance->environment.raw_get<sol::object>("behavior") : sol::object();
    if (!table.is<sol::table>())
      return names;
    for (const auto &[key, value] : table.as<sol::table>())
      if (key.get_type() == sol::type::string && value.is<sol::protected_function>())
        names.push_back(key.as<std::string>());
    std::sort(names.begin(), names.end());
    return names;
  }

  // Scripts whose file changed are loaded again: their functions are replaced, entities keep their fields
  void reloadChanged() {
    if (!DeveloperTools::enabled()) // the files of a game for players do not change
      return;
    modules.reloadChanged(); // first: a script loaded again may use what is new in one
    auto reload = [&](Instance &instance, const sol::object &self) {
      if (modifiedTime(instance.path) == instance.loadedTime)
        return;
      LOG_I("[Script] Reloaded %s", displayName(instance.path).c_str());
      if (load(instance) && instance.started)
        call(instance, "onReload", self);
    };
    for (auto &[entity, instance] : instances)
      reload(instance, sol::make_object(lua, engine.entity(entity)));
    if (hasGameScript)
      reload(gameScript, sol::lua_nil);
  }

  // --- Entities -------------------------------------------------------------------------------------------------

  sol::table &fieldsOf(Entity entity) override {
    auto it = fields.find(entity);
    if (it == fields.end())
      it = fields.emplace(entity, lua.create_table()).first;
    return it->second;
  }

  // A script sees an entity that is gone (or was never found) as nil
  sol::object entityObject(const GameEntity &entity) override {
    return entity.valid() ? sol::make_object(lua, entity) : sol::lua_nil;
  }

  // Instances for entities that got a Script, gone for those that lost it (or were destroyed)
  void syncInstances() {
    for (auto it = instances.begin(); it != instances.end();) {
      const Script *script = engine.tryGet<Script>(it->first);
      if (!script || script->path != it->second.written)
        it = instances.erase(it);
      else
        ++it;
    }
    for (auto it = fields.begin(); it != fields.end();)
      it = engine.entity(it->first).valid() ? std::next(it) : fields.erase(it);
    for (auto it = appliedProperties.begin(); it != appliedProperties.end();)
      it = instances.count(it->first) ? std::next(it) : appliedProperties.erase(it);

    engine.getComponentManager().forEachComponent<Script>([&](Entity entity, Script &script) {
      if (script.path.empty() || instances.count(entity))
        return;
      Instance &instance = instances[entity];
      instance.written = script.path;
      instance.owner = entity;
      instance.path = EngineConfig::resolveAsset(script.path);
      load(instance);
    });
  }

  void update(float deltaTime) {
    reloadCheck -= deltaTime > 0.0f ? deltaTime : 1.0f / 60.0f;
    if (reloadCheck <= 0.0f) {
      reloadCheck = 0.5f;
      reloadChanged();
    }
    syncInstances();
    owned.releaseDead();
    if (!routines.empty() || !actions.empty())
      pruneRoutines();

    if (hasGameScript && !gameScript.started) {
      gameScript.started = true;
      call(gameScript, "onStart");
    }
    if (hasSideScript && !sideScript.started) {
      sideScript.started = true;
      call(sideScript, "onStart");
    }
    // A copy of the list: scripts may create and destroy entities (with scripts) while running
    std::vector<Entity> entities;
    entities.reserve(instances.size());
    for (auto &[entity, instance] : instances)
      entities.push_back(entity);
    std::sort(entities.begin(), entities.end());

    for (Entity entity : entities) {
      auto it = instances.find(entity);
      if (it == instances.end() || !engine.entity(entity).valid())
        continue;
      applyProperties(entity, it->second);
      if (!it->second.started) {
        it->second.started = true;
        call(it->second, "onStart", engine.entity(entity));
      }
    }
    if (hasGameScript)
      call(gameScript, "onUpdate", deltaTime);
    if (hasSideScript)
      call(sideScript, "onUpdate", deltaTime);
    for (Entity entity : entities) {
      auto it = instances.find(entity);
      if (it != instances.end() && engine.entity(entity).valid())
        call(it->second, "onUpdate", engine.entity(entity), deltaTime);
    }

    // Contacts and overlaps, to both entities' scripts
    auto notify = [&](Entity self, Entity other, const char *name, auto &&...extra) {
      auto it = instances.find(self);
      if (it != instances.end() && engine.entity(self).valid() && engine.entity(other).valid())
        call(it->second, name, engine.entity(self), engine.entity(other), extra...);
    };
    const std::vector<PhysicsContact> contacts = engine.physics().contacts();
    for (const PhysicsContact &contact : contacts) {
      notify(contact.a, contact.b, "onContact", contact.point, contact.normal);
      notify(contact.b, contact.a, "onContact", contact.point, -contact.normal);
    }
    const std::vector<PhysicsJointBreak> breaks = engine.physics().jointBreaks();
    for (const PhysicsJointBreak &broken : breaks) {
      auto it = instances.find(broken.entity);
      if (it != instances.end() && engine.entity(broken.entity).valid())
        call(it->second, "onJointBroken", engine.entity(broken.entity), broken.force, broken.torque);
    }
    const std::vector<PhysicsContactEnd> ends = engine.physics().contactEnds();
    for (const PhysicsContactEnd &end : ends) {
      notify(end.a, end.b, "onContactEnd");
      notify(end.b, end.a, "onContactEnd");
    }
    if (!instances.empty()) {
      const std::vector<CollisionEvent> overlaps = engine.findCollisions();
      for (const CollisionEvent &pair : overlaps) {
        notify(pair.a, pair.b, "onOverlap");
        notify(pair.b, pair.a, "onOverlap");
      }
    }
  }

  // An animation state machine moved to another state: the entity's script hears of it
  void animationStateChanged(Entity entity, const std::string &from, const std::string &to, const std::string &layer) {
    auto it = instances.find(entity);
    if (it != instances.end() && it->second.started && engine.entity(entity).valid())
      call(it->second, "onStateChanged", engine.entity(entity), from, to, layer);
  }

  // An animation event of the entity's state machine: its script hears of it, like of a state change
  void animationEvent(Entity entity, const AnimationEvent &event) {
    auto it = instances.find(entity);
    if (it == instances.end() || !it->second.started || !engine.entity(entity).valid())
      return;
    static const char *const phases[] = {"fire", "begin", "end"};
    call(it->second, "onAnimationEvent", engine.entity(entity), event.name, phases[static_cast<int>(event.phase)],
         event.layer);
  }

  // --- Coroutines -----------------------------------------------------------------------------------------------

  void finishRoutine(const std::shared_ptr<Routine> &routine) {
    routine->finished = true;
    engine.time().cancel(routine->timer);
    routines.erase(routine->id);
  }

  // Runs the routine until it waits, ends or fails
  void resumeRoutine(const std::shared_ptr<Routine> &routine) {
    if (routine->finished)
      return;
    if (routine->owner != -1 && !engine.entity(routine->owner).valid()) {
      finishRoutine(routine);
      return;
    }
    ScriptOwnership::Scope scope(owned, routine->owner); // what the coroutine opens belongs to its entity
    lua_State *thread = routine->thread.thread_state();
    int results = 0;
    const int status = lua_resume(thread, lua.lua_state(), std::exchange(routine->arguments, 0), &results);
    if (status == LUA_YIELD) {
      // What it yielded is the seconds to wait (wait() with nothing, or a bare coroutine.yield(): the next frame)
      const float seconds =
          results > 0 && lua_isnumber(thread, -results) ? static_cast<float>(lua_tonumber(thread, -results)) : 0.0f;
      lua_pop(thread, results);
      if (!routine->finished) // not stopped from inside itself
        routine->timer = engine.time().after(seconds, [this, routine]() { resumeRoutine(routine); });
      return;
    }
    if (status != LUA_OK) {
      const char *message = lua_tostring(thread, -1);
      report(routine->where, message ? message : "error in a coroutine");
      routine->raised = true;
    } else {
      routine->succeeded = results == 0 || !lua_isboolean(thread, -results) || lua_toboolean(thread, -results);
      lua_pop(thread, results);
    }
    finishRoutine(routine);
  }

  // Starts `function` as a coroutine, running it now up to its first wait; returns a handle for engine.stop
  int startRoutine(const sol::protected_function &function, Entity owner, const char *where) override {
    auto routine = std::make_shared<Routine>();
    routine->id = nextRoutine++;
    routine->owner = owner;
    routine->where = where;
    routine->thread = sol::thread::create(lua.lua_state());
    function.push(routine->thread.thread_state());
    routines[routine->id] = routine;
    const int id = routine->id;
    resumeRoutine(routine);
    return id;
  }

  // The function of the script's `behavior` table, if it has it
  sol::object behaviorFunction(Instance &instance, const std::string &name) {
    if (!instance.environment.valid()) // the file never loaded
      return sol::lua_nil;
    const sol::object table = instance.environment.raw_get<sol::object>("behavior");
    if (!table.is<sol::table>())
      return sol::lua_nil;
    const sol::object function = table.as<sol::table>()[name];
    return function.is<sol::protected_function>() ? function : sol::object(sol::lua_nil);
  }

  Instance *startedInstance(Entity entity) {
    const auto it = instances.find(entity);
    return it != instances.end() && it->second.started && engine.entity(entity).valid() ? &it->second : nullptr;
  }

  std::optional<BehaviorStatus> runAction(Entity entity, BehaviorCall &call) {
    Instance *instance = startedInstance(entity);
    if (call.routine == 0) {
      const sol::object function = instance ? behaviorFunction(*instance, call.name) : sol::object(sol::lua_nil);
      if (function == sol::lua_nil)
        return std::nullopt;
      if (instance->broken)
        return BehaviorStatus::Failure;
      auto routine = std::make_shared<Routine>();
      routine->id = nextRoutine++;
      routine->owner = entity;
      routine->where = instance->path;
      routine->thread = sol::thread::create(lua.lua_state());
      lua_State *thread = routine->thread.thread_state();
      function.push(thread);
      sol::stack::push(thread, engine.entity(entity));
      sol::stack::push(thread, call.with);
      routine->arguments = 2;
      call.routine = routine->id;
      routines[routine->id] = routine;
      actions[routine->id] = routine;
      resumeRoutine(routine);
      instance = startedInstance(entity); // it may have destroyed itself
    }
    const auto it = actions.find(call.routine);
    if (it == actions.end())
      return BehaviorStatus::Failure;
    const std::shared_ptr<Routine> routine = it->second;
    if (call.stopped) {
      actions.erase(it);
      if (!routine->finished)
        finishRoutine(routine);
      if (instance)
        this->call(*instance, "onActionStopped", engine.entity(entity), call.name);
      return BehaviorStatus::Failure;
    }
    if (!routine->finished)
      return BehaviorStatus::Running;
    actions.erase(it);
    if (routine->raised && instance)
      instance->broken = true; // like an error in onUpdate: said once, until the file changes
    return routine->succeeded ? BehaviorStatus::Success : BehaviorStatus::Failure;
  }

  std::optional<bool> checkCondition(Entity entity, const std::string &name, const std::string &with) {
    Instance *instance = startedInstance(entity);
    const sol::object function = instance ? behaviorFunction(*instance, name) : sol::object(sol::lua_nil);
    if (function == sol::lua_nil)
      return std::nullopt;
    if (instance->broken)
      return false;
    ScriptOwnership::Scope scope(owned, entity);
    const std::string path = instance->path;
    const sol::protected_function_result result = function.as<sol::protected_function>()(engine.entity(entity), with);
    if (!result.valid()) {
      const sol::error error = result;
      report(path, error.what());
      if (Instance *still = startedInstance(entity))
        still->broken = true;
      return false;
    }
    return lua_toboolean(result.lua_state(), result.stack_index()) != 0 && result.return_count() > 0;
  }

  void stopRoutine(int id) override {
    auto it = routines.find(id);
    if (it != routines.end())
      finishRoutine(it->second);
  }

  // Routines of entities that are gone end now, not when their wait is over
  void pruneRoutines() {
    std::vector<std::shared_ptr<Routine>> gone;
    for (const auto &entry : routines)
      if (entry.second->owner != -1 && !engine.entity(entry.second->owner).valid())
        gone.push_back(entry.second);
    for (const auto &routine : gone)
      finishRoutine(routine);
    for (auto it = actions.begin(); it != actions.end();)
      it = engine.entity(it->second->owner).valid() ? std::next(it) : actions.erase(it);
  }
};

ScriptSystem::ScriptSystem(Engine &engine) : m_impl(std::make_unique<Impl>(engine)) {}
ScriptSystem::~ScriptSystem() = default;

void ScriptSystem::update(float deltaTime) { m_impl->update(deltaTime); }

void ScriptSystem::entityDestroyed(Entity entity) { m_impl->owned.release(entity); }

void ScriptSystem::clearAreaOwnership() { m_impl->owned.clearAreas(); }

void ScriptSystem::reset() {
  Impl &impl = *m_impl;
  impl.owned.releaseAll(); // the entities are replaced wholesale: what their scripts opened goes with them
  impl.instances.clear();
  while (!impl.routines.empty())
    impl.finishRoutine(impl.routines.begin()->second);
  impl.actions.clear();
  impl.fields.clear();
  impl.appliedProperties.clear();
  impl.gameTable = impl.lua.create_named_table("game"); // shared state starts over too
  impl.lua.collect_garbage();
  if (impl.hasGameScript) {
    impl.gameScript = Impl::Instance{};
    impl.gameScript.path = impl.gameScriptPath;
    impl.load(impl.gameScript);
  }
}

bool ScriptSystem::runGameScript(const std::string &path) {
  Impl &impl = *m_impl;
  impl.gameScriptPath = EngineConfig::resolveAsset(path);
  impl.gameScript = Impl::Instance{};
  impl.gameScript.path = impl.gameScriptPath;
  impl.hasGameScript = true;
  return impl.load(impl.gameScript);
}

bool ScriptSystem::runSideScript(const std::string &path) {
  Impl &impl = *m_impl;
  impl.sideScript = Impl::Instance{};
  impl.sideScript.path = EngineConfig::resolveAsset(path);
  impl.hasSideScript = true;
  return impl.load(impl.sideScript);
}

std::vector<ScriptProperty> ScriptSystem::getProperties(Entity entity) { return m_impl->propertiesOf(entity); }

bool ScriptSystem::hasStarted(Entity entity) const { return m_impl->startedInstance(entity) != nullptr; }
std::optional<BehaviorStatus> ScriptSystem::runAction(Entity entity, BehaviorCall &call) {
  return m_impl->runAction(entity, call);
}
std::optional<bool> ScriptSystem::checkCondition(Entity entity, const std::string &name, const std::string &with) {
  return m_impl->checkCondition(entity, name, with);
}

std::vector<std::string> ScriptSystem::behaviorFunctions(Entity entity) { return m_impl->behaviorFunctions(entity); }

sol::state &ScriptSystem::lua() { return m_impl->lua; }
const std::string &ScriptSystem::getLastError() const { return m_impl->lastError; }
void ScriptSystem::menuOpened(const std::string &menu) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onMenuOpened", menu);
}
void ScriptSystem::menuClosed(const std::string &menu) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onMenuClosed", menu);
}
void ScriptSystem::menuAction(const std::string &menu, const std::string &name) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onMenuAction", menu, name);
}
void ScriptSystem::areaLoaded(const std::string &scene) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onAreaLoaded", scene);
  if (impl.hasSideScript)
    impl.call(impl.sideScript, "onAreaLoaded", scene);
}
void ScriptSystem::teleported(Entity entity) {
  Impl &impl = *m_impl;
  if (!impl.engine.entity(entity).valid())
    return;
  auto it = impl.instances.find(entity);
  if (it != impl.instances.end() && it->second.started)
    impl.call(it->second, "onTeleported", impl.engine.entity(entity));
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onTeleported", impl.engine.entity(entity));
  if (impl.hasSideScript)
    impl.call(impl.sideScript, "onTeleported", impl.engine.entity(entity));
}
void ScriptSystem::lockChanged(Entity follower, Entity target) {
  Impl &impl = *m_impl;
  sol::object locked = impl.engine.entity(target).valid() ? sol::make_object(impl.lua, impl.engine.entity(target))
                                                          : sol::object(sol::lua_nil);
  if (impl.engine.entity(follower).valid()) {
    auto it = impl.instances.find(follower);
    if (it != impl.instances.end() && it->second.started)
      impl.call(it->second, "onLockChanged", impl.engine.entity(follower), locked);
  }
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onLockChanged", locked);
  if (impl.hasSideScript)
    impl.call(impl.sideScript, "onLockChanged", locked);
}
void ScriptSystem::sceneLoaded(const std::string &path) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onSceneLoaded", path);
  if (impl.hasSideScript)
    impl.call(impl.sideScript, "onSceneLoaded", path);
}
void ScriptSystem::areaUnloaded(const std::string &scene) {
  Impl &impl = *m_impl;
  if (impl.hasGameScript)
    impl.call(impl.gameScript, "onAreaUnloaded", scene);
  if (impl.hasSideScript)
    impl.call(impl.sideScript, "onAreaUnloaded", scene);
}
void ScriptSystem::animationStateChanged(Entity entity, const std::string &from, const std::string &to,
                                         const std::string &layer) {
  m_impl->animationStateChanged(entity, from, to, layer);
}
void ScriptSystem::navLink(Entity entity, Entity link, bool started) {
  Impl &impl = *m_impl;
  const auto it = impl.instances.find(entity);
  if (it == impl.instances.end() || !it->second.started || !impl.engine.entity(entity).valid())
    return;
  std::optional<GameEntity> over; // nil when it is gone
  if (impl.engine.entity(link).valid())
    over = impl.engine.entity(link);
  impl.call(it->second, "onNavLink", impl.engine.entity(entity), over, started ? "start" : "end");
}
void ScriptSystem::pairEnded(Entity entity, Entity other, bool broken) {
  Impl &impl = *m_impl;
  const auto it = impl.instances.find(entity);
  if (it == impl.instances.end() || !it->second.started || !impl.engine.entity(entity).valid())
    return;
  std::optional<GameEntity> partner; // nil when it is gone
  if (impl.engine.entity(other).valid())
    partner = impl.engine.entity(other);
  impl.call(it->second, "onPairEnded", impl.engine.entity(entity), partner, broken);
}
void ScriptSystem::animationEvent(Entity entity, const AnimationEvent &event) { m_impl->animationEvent(entity, event); }
size_t ScriptSystem::getInstanceCount() const { return m_impl->instances.size(); }
size_t ScriptSystem::getOwnerCount() const { return m_impl->owned.ownerCount(); }
