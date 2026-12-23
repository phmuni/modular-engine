#pragma once
// Space Aliens: a Lua game, the reference for making one. It lives in assets/games/aliens/ (the scene, the prefabs, the
// scripts and the documents of its menus and HUD); this only loads its scene and starts its game script, as the Lua
// runner does for a project (runner/main.cpp).

#include "foundation/core/engine.h"
#include "scripting/scriptSystem.h"
#include <string>

class SpaceAliens : public App {
  bool m_started = false;

public:
  void setup(Engine &engine) override {
    engine.setGameName("SpaceAliens");           // its own save data: the best score and the player's options
    engine.setState(Toggle::FreeCamera, false);  // the game's scripts drive the camera
    engine.setState(Toggle::CursorLock, false);  // the mouse clicks the menus
    engine.loadScene("games/aliens/scene.json"); // the game script starts once it is in (onSceneLoaded)
  }

  void onSceneLoaded(Engine &engine, const std::string &) override {
    if (m_started)
      return;
    m_started = true;
    engine.scripts().runGameScript("games/aliens/scripts/game.lua");
  }

  void update(Engine &, float) override {} // the scripts do the work
};
