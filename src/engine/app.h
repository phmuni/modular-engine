#pragma once
// A game's own C++ code: what the engine calls. Override what the game needs; a project written in Lua alone needs
// none. runProject (engine/project.h) runs it with the scenes and the script the project's project.json names.

#include <string>

class Engine;

class App {
public:
  virtual ~App() = default;

  // Once, after the engine started and before the first scene loads: register components, hand functions to the scripts
  virtual void setup(Engine & /*engine*/) {}
  // Every frame; deltaTime is in seconds of game time
  virtual void update(Engine & /*engine*/, float /*deltaTime*/) {}
  // After Engine::loadScene replaced the entities; entities the app kept handles to are gone
  virtual void onSceneLoaded(Engine & /*engine*/, const std::string & /*path*/) {}
  // After the editor's Stop put back the entities and components it saved on Play. Entity handles taken before Play
  // are valid again; state the app keeps in its own members (not in components) may want resetting here.
  virtual void onPlayStopped(Engine & /*engine*/) {}
};
