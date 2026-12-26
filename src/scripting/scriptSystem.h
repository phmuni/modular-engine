#pragma once
// Lua scripting: entity scripts (the Script component), a game script, and the engine's API for both.
//
// Scripts run every frame after the app's update (not while the editor is editing), are reloaded when their file
// changes (keeping the state on `self`), and report errors with their file and line without stopping the game. C++
// can add its own functions and types for scripts through lua() (include <sol/sol.hpp> for that), e.g.
//   engine.scripts().lua()["pathfind"] = [](glm::vec3 from, glm::vec3 to) { return findPath(from, to); };

#include "components/script.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/ai/behaviorTree.h"
#include "systems/animation/animationEvent.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Engine;
namespace sol {
class state;
}

// A value a script declares in its `properties` table, with the script's own value as the default
struct ScriptProperty {
  std::string name;
  ScriptValue value;
};

class ScriptSystem : public BaseSystem {
public:
  explicit ScriptSystem(Engine &engine);
  ~ScriptSystem();

  void update(float deltaTime);
  // Forgets every script's state: entity scripts start again (onStart), and the game script runs again from the
  // top (onStart). For when the entities were replaced wholesale (the editor's Stop).
  void reset();

  // A script for the whole game, not tied to an entity: onStart() once, onUpdate(dt) every frame. Its globals and
  // the shared `game` table are seen by every script.
  bool runGameScript(const std::string &path);
  // A second game script beside the first, with the same globals and `game` table and its own onStart and onUpdate
  // (it starts after the game script's). Not tied to what the game script is, so it can drive any game: the engine's
  // --script option uses it. A path that is not absolute is relative to assets/, like the game script's.
  bool runSideScript(const std::string &path);

  // The properties the entity's script declares, by name, with their defaults (empty if it has no script, or the file
  // is missing or broken). Reads the file if the game has not started it (the editor asks while editing), running its
  // top level once; a changed file is read again.
  std::vector<ScriptProperty> getProperties(Entity entity);

  // Tells the game script that a menu opened or closed, or that a button of its document asked for an action
  // (onMenuOpened(menu), onMenuClosed(menu), onMenuAction(menu, name)); the pause menu's name is "pause"
  void menuOpened(const std::string &menu);
  void menuClosed(const std::string &menu);
  void menuAction(const std::string &menu, const std::string &name);

  // Tells the game script (and the --script one) that a streamed area (see StreamingSystem) finished loading or is
  // gone: onAreaLoaded(scene), onAreaUnloaded(scene), with the scene as the world file spells it
  void areaLoaded(const std::string &scene);
  // A teleport is over (GameEntity::teleport): the entity's script gets onTeleported(self), the game script
  // onTeleported(entity)
  void teleported(Entity entity);
  // The camera's lock-on target changed (-1: let go): onLockChanged(self, target) on the followed entity's script,
  // onLockChanged(target) on the game's
  void lockChanged(Entity follower, Entity target);
  // Tells the game script (and the --script one) that a scene replaced the ones that were open (loadScene, the editor's
  // File > Open): onSceneLoaded(path), with the path as it was asked for. A game whose scene that is not can put its
  // menus, HUD and music away.
  void sceneLoaded(const std::string &path);
  void areaUnloaded(const std::string &scene);

  // Tells the entity's script (onStateChanged) that its animation state machine moved from one state to another, in
  // the layer of that name ("base" for the top-level states)
  void animationStateChanged(Entity entity, const std::string &from, const std::string &to, const std::string &layer);

  // Tells the entity's script (onAnimationEvent(self, name, phase, layer), phase "fire", "begin" or "end") of an
  // animation event of its state machine
  void animationEvent(Entity entity, const AnimationEvent &event);
  // The entity starts or ends its way over a NavLink, as an agent or climbing it: onNavLink(self, link, "start" or
  // "end") on its script
  void navLink(Entity entity, Entity link, bool started);
  // A pair the entity was in is over: onPairEnded(self, other, broken) on its script
  void pairEnded(Entity entity, Entity other, bool broken);

  // Whether the entity's script ran its onStart
  bool hasStarted(Entity entity) const;
  // Behavior trees (docs/ai.md): the functions of the `behavior` table of the entity's script. An action begins as a
  // coroutine in the first call for it, and the ones after ask how it goes; it failed when it returns false or raises
  // an error. With `call.stopped` it ends, and the script gets onActionStopped(self, name). Nothing when the script has
  // no function of that name.
  std::optional<BehaviorStatus> runAction(Entity entity, BehaviorCall &call);
  std::optional<bool> checkCondition(Entity entity, const std::string &name, const std::string &with);
  // The names of those functions, for the editor; reads the file as getProperties does
  std::vector<std::string> behaviorFunctions(Entity entity);

  // An entity is being destroyed: what its script opened (documents, menus, music, timers, tweens, click handlers)
  // goes with it. SceneSystem calls it for every entity it destroys; update() also catches any that were removed
  // another way. The game script's things are not touched.
  void entityDestroyed(Entity entity);
  // Forgets script-area ownership when the active scene is replaced (areas never survive a scene switch)
  void clearAreaOwnership();

  // The Lua state, to give scripts more functions or types from C++ (with sol2)
  sol::state &lua();

  // The last error (file:line: message), until that script loads and runs cleanly again; empty when all is well
  const std::string &getLastError() const;
  size_t getInstanceCount() const;
  // How many entities hold something their script opened (see scriptOwnership.h), for tests
  size_t getOwnerCount() const;

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
