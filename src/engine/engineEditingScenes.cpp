// EngineEditing: unsaved changes, saving and renaming scenes, and the worlds they stream. See engineEditing.h.

#include "engine/engine.h"

#include "components/prefabInstance.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFiles.h"
#include "engine/engineEditing.h"
#include "engine/gameProgress.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/typeName.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/particleSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <sstream>
#include <utility>

bool EngineEditing::moveToScene(Entity entity, std::string_view path) {
  const int scene = m_engine.m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1 || !m_engine.m_entityManager.isAlive(entity) || m_engine.m_entityManager.sceneOf(entity) == -1)
    return false;
  // A part of a prefab instance cannot be moved alone; the instance root (outer == -1) can.
  if (const PrefabPart *part = m_engine.tryGet<PrefabPart>(entity)) {
    if (!m_engine.has<PrefabInstance>(entity) || part->outer != -1) {
      LOG_W("[Scene] moveToScene: entity %d is part of a prefab instance; move the instance root instead", entity);
      return false;
    }
  }
  const bool ownCheckpoint = !m_openCheckpoint;
  if (ownCheckpoint)
    beginCheckpoint();
  auto &transformSystem = m_engine.m_systemManager.getSystem<TransformSystem>();
  const Entity parent = transformSystem.getParent(m_engine.m_componentManager, entity);
  if (parent != -1 && m_engine.m_entityManager.sceneOf(parent) != scene)
    transformSystem.setParent(m_engine.m_componentManager, entity, -1);
  m_engine.m_entityManager.setSceneOf(entity, scene);
  for (Entity descendant : transformSystem.getDescendants(m_engine.m_componentManager, entity))
    if (m_engine.m_entityManager.sceneOf(descendant) != -1)
      m_engine.m_entityManager.setSceneOf(descendant, scene);
  m_dirtyValid = false;
  if (ownCheckpoint)
    endCheckpoint();
  return true;
}

void EngineEditing::markSceneClean(int scene) {
  m_unmarkedScenes.erase(scene);
  m_savedHash[scene] = std::hash<std::string>{}(m_engine.getSceneSerializer().fingerprint(scene));
  m_dirtyValid = false;
}

// What a running game did to a scene streaming loaded is not an edit: the scene counts as clean as it is when the
// editor first looks (it asks for the dirty state as it opens, and an edit begins with a checkpoint, which calls this)
void EngineEditing::markUnmarkedScenes() const {
  const SceneSerializer &serializer = m_engine.m_systemManager.getSystem<SceneSerializer>();
  for (int scene : m_unmarkedScenes)
    m_savedHash[scene] = std::hash<std::string>{}(serializer.fingerprint(scene));
  m_unmarkedScenes.clear();
}

void EngineEditing::refreshDirty() const {
  if (m_dirtyValid && m_dirtyRevision == m_editRevision)
    return;
  m_dirtyScenes.clear();
  const SceneSerializer &serializer = m_engine.m_systemManager.getSystem<SceneSerializer>();
  markUnmarkedScenes();
  static const size_t kEmpty = std::hash<std::string>{}("[]"); // a scene nothing was made in
  auto checkScene = [&](const EntityManager::Scene &scene) {
    const auto saved = m_savedHash.find(scene.id);
    if (std::hash<std::string>{}(serializer.fingerprint(scene.id)) !=
        (saved == m_savedHash.end() ? kEmpty : saved->second))
      m_dirtyScenes.insert(scene.id);
  };
  if (const EntityManager::Scene *game = m_engine.m_entityManager.gameScene())
    checkScene(*game);
  for (const EntityManager::Scene &scene : m_engine.m_entityManager.scenes())
    checkScene(scene);
  m_dirtyValid = true;
  m_dirtyRevision = m_editRevision;
}

bool EngineEditing::isSceneDirty() const {
  refreshDirty();
  return !m_dirtyScenes.empty();
}

bool EngineEditing::isSceneDirty(std::string_view path) const {
  refreshDirty();
  const int id = m_engine.m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  return id != -1 && m_dirtyScenes.count(id) > 0;
}

std::vector<std::string> EngineEditing::dirtyScenes() const {
  refreshDirty();
  std::vector<std::string> paths;
  if (const EntityManager::Scene *game = m_engine.m_entityManager.gameScene())
    if (m_dirtyScenes.count(game->id))
      paths.push_back(game->path);
  for (const EntityManager::Scene &scene : m_engine.m_entityManager.scenes())
    if (m_dirtyScenes.count(scene.id))
      paths.push_back(scene.path);
  return paths;
}

bool EngineEditing::saveSceneTo(int scene, std::string_view path) {
  const std::string key = SceneSerializer::sceneKey(std::string(path));
  const int other = m_engine.m_entityManager.findAnySceneByKey(key);
  if (other != -1 && other != scene) {
    LOG_E("[Engine] Not saving to %s: it is another open scene's file", std::string(path).c_str());
    return false;
  }
  // Entities made in the editor since the last save get their save ids, so the file names each of them
  m_engine.m_systemManager.getSystem<SceneSerializer>().assignSaveIds(scene);
  if (!m_engine.m_systemManager.getSystem<SceneSerializer>().save(std::string(path), false, scene))
    return false;
  m_engine.m_entityManager.setScenePath(scene, std::string(path), key);
  markSceneClean(scene);
  return true;
}

bool EngineEditing::saveScene(std::string_view path) {
  int scene = m_engine.m_entityManager.activeScene();
  if (scene == -1)
    scene = m_engine.m_entityManager.openScene("", "");
  return saveSceneTo(scene, path);
}

bool EngineEditing::saveOpenScene(std::string_view path) {
  const int scene = m_engine.m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1) {
    LOG_W("[Engine] saveOpenScene: %s is not open", std::string(path).c_str());
    return false;
  }
  return saveSceneTo(scene, m_engine.m_entityManager.findScene(scene)->path);
}

bool EngineEditing::renameScene(std::string_view path, std::string_view name, std::string *error,
                                std::vector<std::string> *scripts) {
  namespace fs = std::filesystem;
  auto fail = [&](const std::string &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (isTesting() || !m_engine.m_pendingScenes.empty() || m_engine.m_newScenePending)
    return fail(isTesting() ? "Not while a test is running" : "A scene is still loading");
  const std::string newName = sceneFiles::fileName(name, error);
  if (newName.empty())
    return false;
  const std::string oldPath(path);
  const std::string oldName = fs::path(oldPath).filename().string();
  if (newName == oldName)
    return true;
  // The same spelling of the folder; a file that is there already is only this one under other capitals
  const std::string newPath = oldPath.substr(0, oldPath.size() - oldName.size()) + newName;
  const fs::path oldFile = EngineConfig::resolveAsset(oldPath);
  const fs::path newFile = oldFile.parent_path() / newName;
  std::error_code code;
  if (oldPath.empty() || !fs::exists(oldFile, code))
    return fail("The scene has no file yet: save it first");
  for (const fs::path &taken : {newFile, fs::path(EngineConfig::resolveAsset(newPath))})
    if (fs::exists(taken, code) && !fs::equivalent(taken, oldFile, code))
      return fail(newName + " already exists");

  // What names the file, read before it has another name
  const std::string key = SceneSerializer::sceneKey(oldPath);
  std::vector<std::pair<fs::path, std::string>> edited; // a file and its new text
  std::vector<std::string> mentions;
  const auto look = [&](const fs::path &file) {
    const bool script = file.extension() == ".lua";
    if (!script && file.extension() != ".json")
      return;
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    if (!in || text.str().find(oldName) == std::string::npos)
      return;
    if (script) {
      mentions.push_back(EngineConfig::relativePath(file.string()));
      return;
    }
    const bool project = file.filename() == "project.json"; // its paths may be relative to its own folder
    std::string renamed = sceneFiles::withRenamedFile(text.str(), oldName, newName, [&](const std::string &named) {
      std::error_code missing; // a path of nothing is not this file
      return SceneSerializer::sceneKey(named) == key ||
             (project && fs::equivalent(file.parent_path() / named, oldFile, missing));
    });
    if (renamed != text.str())
      edited.emplace_back(file, std::move(renamed));
  };
  look(EngineConfig::resolvePath("../project.json"));
  for (const std::string &folder : EngineConfig::resolveFolders(EngineConfig::ASSETS_PREFIX))
    for (fs::recursive_directory_iterator it(folder, code), end;; it.increment(code)) {
      if (code)
        return fail("Could not read " + folder + ": " + code.message());
      if (it == end)
        break;
      std::error_code ignored;
      if (it->is_regular_file(ignored))
        look(it->path());
    }

  // The areas of the open scenes, which may have edits of their own: those stay unsaved, the new name does not count
  endCheckpoint();
  refreshDirty();
  const std::unordered_set<int> dirty(m_dirtyScenes.begin(), m_dirtyScenes.end());
  std::vector<std::pair<int, SceneWorld>> worlds;
  std::vector<std::string> pinned;
  for (const EntityManager::Scene &scene : m_engine.m_entityManager.scenes()) {
    SceneWorld world = scene.world;
    bool names = false;
    for (SceneArea &area : world.areas) {
      const bool pin = scene.id == m_engine.m_entityManager.activeScene() && isStreamingAreaPinned(area.scene);
      if (SceneSerializer::sceneKey(area.scene) == key) {
        area.scene.replace(area.scene.size() - oldName.size(), oldName.size(), newName);
        names = true;
      }
      if (pin)
        pinned.push_back(area.scene);
    }
    if (names)
      worlds.emplace_back(scene.id, std::move(world));
  }

  // The new texts go beside their files first, so nothing is changed unless all of them can be, and no file is ever
  // left half written
  const auto temporary = [](fs::path file) { return file += ".renaming"; };
  const auto discard = [&] {
    std::error_code ignored;
    for (const auto &[file, text] : edited)
      fs::remove(temporary(file), ignored);
  };
  for (const auto &[file, text] : edited) {
    std::ofstream out(temporary(file), std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out || !std::ofstream(file, std::ios::binary | std::ios::app)) {
      discard();
      return fail("Could not write " + file.filename().string() + ", which names " + oldName);
    }
  }
  fs::rename(oldFile, newFile, code);
  if (code) {
    discard();
    return fail("Could not rename " + oldName + ": " + code.message());
  }
  for (const auto &[file, text] : edited) {
    fs::rename(temporary(file), file == oldFile ? newFile : file, code);
    if (code)
      LOG_E("[Engine] renameScene: could not replace %s, which still names %s: %s", file.string().c_str(),
            oldName.c_str(), code.message().c_str());
  }
  discard(); // what could not be put in place

  if (const int id = m_engine.m_entityManager.findAnySceneByKey(key); id != -1)
    m_engine.m_entityManager.setScenePath(id, newPath, SceneSerializer::sceneKey(newPath));
  clearHistory(); // its steps have the old name
  for (auto &[id, world] : worlds) {
    m_engine.m_entityManager.setSceneWorld(id, std::move(world));
    if (!dirty.count(id))
      markSceneClean(id);
    if (id == m_engine.m_entityManager.activeScene()) {
      m_engine.m_streaming.applySceneWorld();
      for (const std::string &scene : pinned)
        pinStreamingArea(scene, true);
    }
  }
  m_dirtyValid = false;
  for (const std::string &script : mentions)
    LOG_W("[Engine] %s still names %s, which is %s now", script.c_str(), oldName.c_str(), newName.c_str());
  if (scripts)
    *scripts = std::move(mentions);
  return true;
}

bool EngineEditing::saveAllScenes() {
  bool ok = true;
  if (const EntityManager::Scene *game = m_engine.m_entityManager.gameScene())
    if (!game->path.empty())
      ok = saveSceneTo(game->id, game->path) && ok;
  const std::vector<EntityManager::Scene> scenes = m_engine.m_entityManager.scenes();
  for (const EntityManager::Scene &scene : scenes) {
    if (scene.path.empty()) {
      if (!m_engine.m_entityManager.entitiesOf(scene.id).empty()) {
        LOG_W("[Engine] saveAllScenes: a scene with no file yet was skipped (saveScene names it)");
        ok = false;
      }
      continue;
    }
    ok = saveSceneTo(scene.id, scene.path) && ok;
  }
  return ok;
}

// What the scenes looked like when saved, for all but the game layer: they are gone
void EngineEditing::forgetSavedScenes() {
  const int gameId = m_engine.m_entityManager.gameSceneId();
  for (auto it = m_savedHash.begin(); it != m_savedHash.end();)
    it = (gameId != -1 && it->first == gameId) ? std::next(it) : m_savedHash.erase(it);
  for (auto it = m_unmarkedScenes.begin(); it != m_unmarkedScenes.end();)
    it = (gameId != -1 && *it == gameId) ? std::next(it) : m_unmarkedScenes.erase(it);
}

bool EngineEditing::savePrefab(Entity root, std::string_view path) {
  return m_engine.getSceneSerializer().savePrefab(root, EngineConfig::resolveAsset(std::string(path)));
}

StreamingWorld EngineEditing::streamingWorld() const {
  return m_engine.m_systemManager.getSystem<StreamingSystem>().world();
}

const std::string &EngineEditing::streamingWorldPath() const {
  return m_engine.m_systemManager.getSystem<StreamingSystem>().worldPath();
}

bool EngineEditing::setStreamingWorld(const StreamingWorld &world, std::string *error) {
  return m_engine.m_systemManager.getSystem<StreamingSystem>().setWorld(world, error);
}

SceneWorld EngineEditing::sceneWorld(std::string_view path) const {
  const int id = m_engine.m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  const EntityManager::Scene *scene = m_engine.m_entityManager.findScene(id);
  return scene ? scene->world : SceneWorld{};
}

bool EngineEditing::setSceneWorld(std::string_view path, const SceneWorld &world, bool recordUndo) {
  if (isTesting())
    return false; // the scene is the game's while it is played
  const int id = m_engine.m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  const EntityManager::Scene *scene = m_engine.m_entityManager.findScene(id);
  if (!scene)
    return false;
  SceneWorld resolved = world;
  if (resolved.areas.empty() && !resolved.world.empty()) {
    StreamingWorld legacy;
    std::string err;
    if (readWorldFile(resolved.world, legacy, err)) {
      resolved.loadDistance = legacy.loadDistance;
      resolved.unloadDistance = legacy.unloadDistance;
      for (const std::string &s : legacy.always) {
        SceneArea area;
        area.scene = s;
        area.load = AreaLoadMode::Always;
        area.hasBounds = false;
        resolved.areas.push_back(std::move(area));
      }
      for (const StreamingArea &sa : legacy.areas) {
        SceneArea area;
        area.scene = sa.scene;
        area.load = AreaLoadMode::Distance;
        area.hasBounds = true;
        area.min = sa.min;
        area.max = sa.max;
        area.ownDistances = sa.ownDistances;
        area.loadDistance = sa.loadDistance;
        area.unloadDistance = sa.unloadDistance;
        area.autoBounds = sa.autoBounds;
        area.margin = sa.margin;
        resolved.areas.push_back(std::move(area));
      }
    }
  }
  if (scene->world == resolved)
    return true;
  if (!recordUndo) {
    m_engine.m_entityManager.setSceneWorld(id, resolved);
    m_dirtyValid = false;
    if (id == m_engine.m_entityManager.activeScene()) {
      if (m_openCheckpoint)
        m_pendingApplySceneWorld = true;
      else
        m_engine.m_streaming.applySceneWorld();
    }
    return true;
  }
  const bool ownCheckpoint = !m_openCheckpoint;
  if (ownCheckpoint)
    beginCheckpoint(); // one undo step, as an entity edit is
  m_engine.m_entityManager.setSceneWorld(id, resolved);
  m_dirtyValid = false;
  if (ownCheckpoint) {
    endCheckpoint();
    if (id == m_engine.m_entityManager.activeScene())
      m_engine.m_streaming.applySceneWorld();
  } else if (id == m_engine.m_entityManager.activeScene()) {
    m_pendingApplySceneWorld = true;
  }
  return true;
}

void EngineEditing::pinStreamingArea(std::string_view scene, bool pinned) {
  m_engine.m_systemManager.getSystem<StreamingSystem>().pin(scene, pinned);
}

bool EngineEditing::isStreamingAreaPinned(std::string_view scene) const {
  return m_engine.m_systemManager.getSystem<StreamingSystem>().isPinned(scene);
}
