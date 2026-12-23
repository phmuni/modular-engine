#pragma once
// Who owns what a script opens. The game script (and the --script one, and C++) lives the whole game, so what it opens
// stays until someone closes it. An entity script lives and dies with its entity, and so with its scene: the documents,
// menus, data models and music (the base track and the tracks it pushes) it opens, the timers and tweens it starts and
// the click handlers it adds belong to that entity, and go when it does (destroyed, its scene unloaded or replaced, an
// area streamed out, Stop).
//
// ScriptSystem tells this class which entity script is running (a call into its instance, a coroutine of it, a callback
// it handed over): current(). The Lua bindings of ui.load, ui.menu, ui.model, sound.music/pushMusic, time.after/every,
// tween.value and ui.onClick go through it, so the entity is noted when it is not -1. A document or menu that the game
// script or another live entity also holds stays open until the last holder is gone; the game script holding it counts
// as one that never goes.

#include "engine/gameTween.h"
#include "engine/menu.h"
#include "foundation/ecs/entityManager.h"
#include "systems/audio/audioSystem.h"
#include "systems/ui/uiModel.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>

class Engine;

class ScriptOwnership {
public:
  explicit ScriptOwnership(Engine &engine) : m_engine(engine) {}

  // The entity whose script is running, -1 for the game script, the --script one and anything C++ calls
  Entity current() const { return m_current; }
  // Makes `owner` the current one until it goes out of scope (errors included), then puts the previous one back
  class Scope {
  public:
    Scope(ScriptOwnership &ownership, Entity owner) : m_ownership(ownership), m_previous(ownership.m_current) {
      ownership.m_current = owner;
    }
    ~Scope() { m_ownership.m_current = m_previous; }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

  private:
    ScriptOwnership &m_ownership;
    Entity m_previous;
  };

  // The calls scripts make that open something, which note the current owner as a holder of it
  bool loadDocument(const std::string &path);
  bool unloadDocument(const std::string &path); // closes it for every holder
  Menu &openMenu(const std::string &path, const MenuOptions &options);
  uint32_t playMusic(std::string_view path, float volume, bool loop);
  // A track pushed on the music stack: popped (with its crossfade) when its entity goes, the track below resuming
  uint32_t pushMusic(std::string_view path, const MusicOptions &options);
  int after(float seconds, std::function<void()> action);
  int every(float seconds, std::function<void()> action);
  int tweenValue(float from, float to, float seconds, Ease ease, std::function<void(float)> onValue,
                 std::function<void()> onComplete);
  bool onClick(const std::string &id, std::function<void()> handler);
  // A data model of the game's documents (see GameUI::model): one an entity script makes goes with it, removed after
  // the documents that entity opened close. The latest script to make a model of a name is the one that holds it.
  std::shared_ptr<UiModel> model(const std::string &name, const ModelValue &initial, UiModel::Events events);
  bool removeModel(const std::string &name);
  // Script-loaded areas (streaming.load / engine.loadSceneAdditive): owned by the entity whose script loaded them,
  // unloaded when the last holding entity goes (global when loaded from the game script, C++ or --script).
  bool loadArea(const std::string &path);
  bool unloadArea(const std::string &path);
  void loadSceneAdditive(const std::string &path);
  // Forgets area ownership on a scene switch (areas never survive loadScene).
  void clearAreas();

  // The entity is gone (or its scripts start over): closes what only it held, stops its music, cancels its timers and
  // tweens and drops its click handlers
  void release(Entity owner);
  // release() for every entity noted that no longer exists (what the destroy path did not reach, like a restore)
  void releaseDead();
  // release() for all of them, for a play session that ends
  void releaseAll();

  // How many entities hold something, for tests
  size_t ownerCount() const { return m_owners.size(); }

private:
  // Who holds a document or a menu: the game (-1), once it loaded it, and the entities
  struct Holders {
    bool global = false;
    std::set<Entity> entities;
    void add(Entity owner) {
      if (owner == -1)
        global = true;
      else
        entities.insert(owner);
    }
    bool empty() const { return !global && entities.empty(); }
  };
  struct Holdings {
    std::set<std::string> documents;
    std::set<std::string> menus;  // by menu name
    std::set<std::string> models; // data models it made, by name
    std::set<std::string> areas;  // script-loaded area keys (SceneSerializer::sceneKey)
    uint32_t music = 0;           // the last base track it started: only one plays, and a newer one is left alone
    std::set<uint32_t> pushed;    // tracks it pushed on the music stack
  };

  Engine &m_engine;
  Entity m_current = -1;
  std::map<std::string, Holders> m_documents; // by path as written
  std::map<std::string, Holders> m_menus;
  std::map<std::string, Entity> m_models; // who made each data model last (-1: the game's)
  std::map<std::string, Holders> m_areas; // by SceneSerializer::sceneKey
  std::map<Entity, Holdings> m_owners;
};
