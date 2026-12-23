#pragma once
// Scene browser: loads the scene files in assets/scenes (and assets/games/*/scenes) and switches between them at
// runtime with [ and ]. Scenes of the same project keep their Game layer; moving to a scene of another project (or
// none) swaps or drops it.

#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/inputSystem.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

class SceneBrowser : public App {
  std::string m_first;
  std::vector<std::string> m_scenes;
  size_t m_current = 0;

  // Finds a project.json in a parent folder of `scenePath` and returns its "game" file path (relative to bin/), or "".
  static std::string projectGameFor(const std::string &scenePath) {
    if (scenePath.empty())
      return {};
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::path(EngineConfig::resolveAsset(scenePath)).parent_path();
    const std::filesystem::path assetsRoot =
        std::filesystem::path(EngineConfig::resolvePath(EngineConfig::ASSETS_PREFIX)).lexically_normal();
    for (int depth = 0; depth < 4 && !dir.empty(); ++depth) {
      const std::filesystem::path projectFile = dir / "project.json";
      if (std::filesystem::exists(projectFile, ec)) {
        std::ifstream in(projectFile);
        const nlohmann::json parsed = nlohmann::json::parse(in, nullptr, false);
        if (!parsed.is_discarded() && parsed.is_object() && parsed.contains("game") && parsed["game"].is_string()) {
          const std::string game = parsed["game"].get<std::string>();
          if (!game.empty())
            return EngineConfig::relativePath((dir / game).lexically_normal().string());
        }
        return {};
      }
      if (dir.lexically_normal() == assetsRoot)
        break;
      dir = dir.parent_path();
    }
    return {};
  }

  void openScene(Engine &engine, const std::string &path) {
    const std::string targetGame = projectGameFor(path);
    const std::string targetKey = SceneSerializer::sceneKey(targetGame);
    const std::string currentKey = SceneSerializer::sceneKey(engine.gameLayerPath());
    if (targetKey != currentKey) {
      if (targetGame.empty())
        engine.unloadGameLayer();
      else
        engine.loadGameLayer(targetGame);
    }
    engine.loadScene(path);
  }

  void refresh(Engine &engine) {
    m_scenes.clear();
    auto addDir = [&](const std::string &dir) {
      for (const std::string &s : engine.getSceneSerializer().listScenes(dir))
        if (SceneSerializer::readKind(s) != "area")
          m_scenes.push_back(s);
    };
    addDir(EngineConfig::SCENES_DIR);
    // Also include scenes from examples/assets/games/*/scenes
    std::error_code ec;
    for (const std::string &gamesDir : EngineConfig::resolveFolders("../assets/games")) {
      for (const auto &entry : std::filesystem::directory_iterator(gamesDir, ec)) {
        const std::filesystem::path scenesSub = entry.path() / "scenes";
        if (std::filesystem::is_directory(scenesSub, ec))
          addDir(EngineConfig::relativePath(scenesSub.string()));
      }
    }
    std::sort(m_scenes.begin(), m_scenes.end());
    m_scenes.erase(std::unique(m_scenes.begin(), m_scenes.end()), m_scenes.end());
  }

  void step(Engine &engine, int direction) {
    refresh(engine); // picks up scenes saved while running
    if (m_scenes.empty())
      return;
    const size_t count = m_scenes.size();
    m_current = (m_current + count + static_cast<size_t>(direction + static_cast<int>(count))) % count;
    openScene(engine, m_scenes[m_current]);
  }

public:
  explicit SceneBrowser(std::string first = {}) : m_first(std::move(first)) {}

  void setup(Engine &engine) override {
    refresh(engine);
    if (m_first.empty() && !m_scenes.empty())
      m_first = m_scenes.front();
    if (m_first.empty()) {
      LOG_W("[SceneBrowser] No scenes in %s", EngineConfig::SCENES_DIR);
      return;
    }
    openScene(engine, m_first);
  }

  void onSceneLoaded(Engine &engine, const std::string &path) override {
    // Plain scenes use the free camera; scenes with a Game layer (like Knight) keep their game camera
    if (engine.gameLayerPath().empty())
      engine.setToggle(Toggle::FreeCamera, true);
    std::string relative = EngineConfig::relativePath(EngineConfig::resolvePath(path));
    auto it = std::find(m_scenes.begin(), m_scenes.end(), relative);
    if (it != m_scenes.end())
      m_current = static_cast<size_t>(it - m_scenes.begin());
    LOG_I("[SceneBrowser] %s  ([ and ] switch scenes)", relative.c_str());
  }

  void update(Engine &engine, float) override {
    if (engine.input().wasKeyPressed(SDL_SCANCODE_LEFTBRACKET))
      step(engine, -1);
    if (engine.input().wasKeyPressed(SDL_SCANCODE_RIGHTBRACKET))
      step(engine, +1);
  }
};
