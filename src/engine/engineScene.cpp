// Engine: scenes, prefabs, the sky, fog and ambient light, play mode, undo and redo.

#include "engine/engine.h"
#include "systems/render/sceneSky.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/prefabInstance.h"
#include "components/saveId.h"
#include "components/tags.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFiles.h"
#include "engine/gameProgress.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "rendering/resources/material.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/ui/gameUISystem.h"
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

namespace {
const std::string kNoScene;
}

const std::string &Engine::activeScene() const {
  const EntityManager::Scene *scene = m_entityManager.findScene(m_entityManager.activeScene());
  return scene ? scene->path : kNoScene;
}

const std::string &Engine::gameLayerPath() const {
  const EntityManager::Scene *game = m_entityManager.gameScene();
  return game ? game->path : kNoScene;
}

bool Engine::loadGameLayer(std::string_view path) {
  if (path.empty()) {
    unloadGameLayer();
    return true;
  }
  auto &serializer = m_systemManager.getSystem<SceneSerializer>();
  const bool wasRuntime = m_entityManager.creatingRuntime();
  m_entityManager.setCreatingRuntime(false);
  const bool loaded = serializer.loadGameLayer(std::string(path));
  m_entityManager.setCreatingRuntime(wasRuntime);
  if (!loaded)
    return false;
  const int gameId = m_entityManager.gameSceneId();
  if (gameId != -1) {
    applySavedProgress(gameId);
    if (!isTesting())
      markSceneClean(gameId);
  }
  if (!isTesting())
    clearHistory();
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  m_systemManager.getSystem<RenderSystem>().prepareSceneShaders(m_componentManager, resources);
  resources.logShaderCompileStats();
  return true;
}

void Engine::unloadGameLayer() {
  const int gameId = m_entityManager.gameSceneId();
  if (gameId == -1)
    return;
  if (!isTesting()) {
    m_savedHash.erase(gameId);
    m_unmarkedScenes.erase(gameId);
  }
  m_systemManager.getSystem<SceneSerializer>().unloadGameLayer();
  m_dirtyValid = false;
  m_systemManager.getSystem<EditorUISystem>().pruneSelection(m_entityManager);
  if (!isTesting())
    clearHistory();
}

std::vector<std::string> Engine::loadedScenes() const {
  std::vector<std::string> paths;
  for (const EntityManager::Scene &scene : m_entityManager.scenes())
    paths.push_back(scene.path);
  return paths;
}

bool Engine::setActiveScene(std::string_view path) {
  const int id = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (id == -1)
    return false;
  m_entityManager.setActiveScene(id);
  m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  return true;
}

bool Engine::moveToScene(Entity entity, std::string_view path) {
  const int scene = m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1 || !m_entityManager.isAlive(entity) || m_entityManager.sceneOf(entity) == -1)
    return false;
  // A part of a prefab instance cannot be moved alone; the instance root (outer == -1) can.
  if (const PrefabPart *part = tryGet<PrefabPart>(entity)) {
    if (!has<PrefabInstance>(entity) || part->outer != -1) {
      LOG_W("[Scene] moveToScene: entity %d is part of a prefab instance; move the instance root instead", entity);
      return false;
    }
  }
  const bool ownCheckpoint = !m_openCheckpoint;
  if (ownCheckpoint)
    beginCheckpoint();
  auto &transformSystem = m_systemManager.getSystem<TransformSystem>();
  const Entity parent = transformSystem.getParent(m_componentManager, entity);
  if (parent != -1 && m_entityManager.sceneOf(parent) != scene)
    transformSystem.setParent(m_componentManager, entity, -1);
  m_entityManager.setSceneOf(entity, scene);
  for (Entity descendant : transformSystem.getDescendants(m_componentManager, entity))
    if (m_entityManager.sceneOf(descendant) != -1)
      m_entityManager.setSceneOf(descendant, scene);
  m_dirtyValid = false;
  if (ownCheckpoint)
    endCheckpoint();
  return true;
}

bool Engine::isLoadingScene() const {
  return std::any_of(m_pendingScenes.begin(), m_pendingScenes.end(), [](const PendingScene &scene) {
    return scene.kind != PendingScene::Kind::Unload && !scene.streamed;
  });
}

void Engine::markSceneClean(int scene) {
  m_unmarkedScenes.erase(scene);
  m_savedHash[scene] = std::hash<std::string>{}(getSceneSerializer().fingerprint(scene));
  m_dirtyValid = false;
}

// What a running game did to a scene streaming loaded is not an edit: the scene counts as clean as it is when the
// editor first looks (it asks for the dirty state as it opens, and an edit begins with a checkpoint, which calls this)
void Engine::markUnmarkedScenes() const {
  const SceneSerializer &serializer = m_systemManager.getSystem<SceneSerializer>();
  for (int scene : m_unmarkedScenes)
    m_savedHash[scene] = std::hash<std::string>{}(serializer.fingerprint(scene));
  m_unmarkedScenes.clear();
}

void Engine::refreshDirty() const {
  if (m_dirtyValid && m_dirtyRevision == m_editRevision)
    return;
  m_dirtyScenes.clear();
  const SceneSerializer &serializer = m_systemManager.getSystem<SceneSerializer>();
  markUnmarkedScenes();
  static const size_t kEmpty = std::hash<std::string>{}("[]"); // a scene nothing was made in
  auto checkScene = [&](const EntityManager::Scene &scene) {
    const auto saved = m_savedHash.find(scene.id);
    if (std::hash<std::string>{}(serializer.fingerprint(scene.id)) !=
        (saved == m_savedHash.end() ? kEmpty : saved->second))
      m_dirtyScenes.insert(scene.id);
  };
  if (const EntityManager::Scene *game = m_entityManager.gameScene())
    checkScene(*game);
  for (const EntityManager::Scene &scene : m_entityManager.scenes())
    checkScene(scene);
  m_dirtyValid = true;
  m_dirtyRevision = m_editRevision;
}

bool Engine::isSceneDirty() const {
  refreshDirty();
  return !m_dirtyScenes.empty();
}

bool Engine::isSceneDirty(std::string_view path) const {
  refreshDirty();
  const int id = m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  return id != -1 && m_dirtyScenes.count(id) > 0;
}

std::vector<std::string> Engine::dirtyScenes() const {
  refreshDirty();
  std::vector<std::string> paths;
  if (const EntityManager::Scene *game = m_entityManager.gameScene())
    if (m_dirtyScenes.count(game->id))
      paths.push_back(game->path);
  for (const EntityManager::Scene &scene : m_entityManager.scenes())
    if (m_dirtyScenes.count(scene.id))
      paths.push_back(scene.path);
  return paths;
}

bool Engine::saveSceneTo(int scene, std::string_view path) {
  const std::string key = SceneSerializer::sceneKey(std::string(path));
  const int other = m_entityManager.findAnySceneByKey(key);
  if (other != -1 && other != scene) {
    LOG_E("[Engine] Not saving to %s: it is another open scene's file", std::string(path).c_str());
    return false;
  }
  // Entities made in the editor since the last save get their save ids, so the file names each of them
  m_systemManager.getSystem<SceneSerializer>().assignSaveIds(scene);
  if (!m_systemManager.getSystem<SceneSerializer>().save(std::string(path), false, scene))
    return false;
  m_entityManager.setScenePath(scene, std::string(path), key);
  markSceneClean(scene);
  return true;
}

bool Engine::saveScene(std::string_view path) {
  int scene = m_entityManager.activeScene();
  if (scene == -1)
    scene = m_entityManager.openScene("", "");
  return saveSceneTo(scene, path);
}

bool Engine::saveOpenScene(std::string_view path) {
  const int scene = m_entityManager.findAnySceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1) {
    LOG_W("[Engine] saveOpenScene: %s is not open", std::string(path).c_str());
    return false;
  }
  return saveSceneTo(scene, m_entityManager.findScene(scene)->path);
}

bool Engine::renameScene(std::string_view path, std::string_view name, std::string *error,
                         std::vector<std::string> *scripts) {
  namespace fs = std::filesystem;
  auto fail = [&](const std::string &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (isTesting() || !m_pendingScenes.empty() || m_newScenePending)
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
  for (const EntityManager::Scene &scene : m_entityManager.scenes()) {
    SceneWorld world = scene.world;
    bool names = false;
    for (SceneArea &area : world.areas) {
      const bool pin = scene.id == m_entityManager.activeScene() && isStreamingAreaPinned(area.scene);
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

  if (const int id = m_entityManager.findAnySceneByKey(key); id != -1)
    m_entityManager.setScenePath(id, newPath, SceneSerializer::sceneKey(newPath));
  clearHistory(); // its steps have the old name
  for (auto &[id, world] : worlds) {
    m_entityManager.setSceneWorld(id, std::move(world));
    if (!dirty.count(id))
      markSceneClean(id);
    if (id == m_entityManager.activeScene()) {
      applySceneWorld();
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

bool Engine::saveAllScenes() {
  bool ok = true;
  if (const EntityManager::Scene *game = m_entityManager.gameScene())
    if (!game->path.empty())
      ok = saveSceneTo(game->id, game->path) && ok;
  const std::vector<EntityManager::Scene> scenes = m_entityManager.scenes();
  for (const EntityManager::Scene &scene : scenes) {
    if (scene.path.empty()) {
      if (!m_entityManager.entitiesOf(scene.id).empty()) {
        LOG_W("[Engine] saveAllScenes: a scene with no file yet was skipped (saveScene names it)");
        ok = false;
      }
      continue;
    }
    ok = saveSceneTo(scene.id, scene.path) && ok;
  }
  return ok;
}

bool Engine::writeScene(std::string_view path, bool includeRuntime) {
  return m_systemManager.getSystem<SceneSerializer>().save(std::string(path), includeRuntime);
}

SceneSerializer &Engine::getSceneSerializer() { return m_systemManager.getSystem<SceneSerializer>(); }

ReflectedComponent &Engine::addReflectedComponent(ReflectedComponent component) {
  ReflectedComponent &stored = m_reflectedComponents.emplace_back(std::move(component));
  getSceneSerializer().registerReflected(stored);
  return stored;
}

// How long a frame during play may take opening the material files of an area on its way. The requests behind it wait
constexpr double MATERIAL_FILES_BUDGET_MS = 1.0;

// What a worker thread does for a scene that is asked for: read the file, parse and check it
struct SceneRead {
  std::optional<SceneSerializer::json> scene;
  SceneSerializer::Needs needs; // written by the worker, read once the future is ready
  // Last, so it goes first: its destructor waits for the worker, which writes `needs`
  std::future<std::optional<SceneSerializer::json>> future;
};

void Engine::queueScene(PendingScene request) {
  if (request.kind != PendingScene::Kind::Unload) {
    // The file is read on a worker (the parse of a big scene is milliseconds); the models start reading as soon as it
    // says which they are (preparePendingScenes)
    request.read = std::make_shared<SceneRead>();
    request.read->future = std::async(
        std::launch::async, [serializer = &getSceneSerializer(), path = request.path, needs = &request.read->needs] {
          auto scene = serializer->read(path);
          if (scene) {
            try {
              *needs = SceneSerializer::needsOf(*scene);
            } catch (const std::exception &error) { // it loads all the same, only not read ahead
              *needs = {};
              LOG_W("[Scene] %s: cannot tell what to read ahead (%s)", path.c_str(), error.what());
            }
          }
          return scene;
        });
  } else {
    request.prepared = true;
  }
  if (request.kind == PendingScene::Kind::Replace)
    m_pendingScenes.clear(); // the newer replace wins
  m_pendingScenes.push_back(std::move(request));
}

// Takes the files the workers finished reading (all of them in a deterministic run, which waits) and starts reading
// their models and textures, so every pending scene's load at once, not one scene after the other
void Engine::preparePendingScenes() {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  for (PendingScene &request : m_pendingScenes) {
    if (request.prepared) {
      if (!m_deterministic && !request.shapesAsked)
        prepareShapes(request);
      continue;
    }
    if (!m_deterministic && request.read->future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      continue;
    request.read->scene = request.read->future.get();
    request.prepared = true;
    if (!request.read->scene)
      continue; // the file could not be read: the log says why, and the request is dropped at its turn
    const SceneSerializer::Needs &needs = request.read->needs;
    request.models = needs.models;
    for (const auto &[material, files] : needs.materials)
      request.materials.push_back(material);
    for (const std::string &model : request.models)
      resources.preloadModel(model); // returns at once for models already loaded or being read
    std::vector<ResourceSystem::TextureRequest> textures;
    for (const auto &[material, files] : needs.materials)
      if (!resources.loadedMaterialFile(
              material)) // a loaded one may have been edited: its textures are what it has now
        for (const auto &[path, kind] : files)
          textures.push_back({path, kind});
    for (const auto &[path, kind] : needs.textures)
      textures.push_back({path, kind});
    resources.preloadTextures(textures);
    for (const ResourceSystem::TextureRequest &texture : textures)
      request.textures.push_back(texture.path);
    request.lightmaps = needs.lightmaps;
    for (const std::string &lightmap : request.lightmaps)
      m_systemManager.getSystem<RenderSystem>().lightmaps().preload(lightmap);
  }
}

void Engine::prepareShapes(PendingScene &request) {
  if (request.kind == PendingScene::Kind::Unload || !request.read || !request.read->scene) {
    request.shapesAsked = true;
    return;
  }
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  if (!m_deterministic)
    for (const std::string &model : request.models)
      if (resources.isModelPending(model))
        return;
  request.shapesAsked = true;
  std::vector<PhysicsSystem::ShapeRequest> shapes;
  for (const SceneSerializer::Needs::Shape &shape : request.read->needs.shapes)
    shapes.push_back({resources.loadMesh(request.models[shape.model]), shape.shape, shape.scale});
  request.shapes = m_systemManager.getSystem<PhysicsSystem>().prepareShapes(shapes);
}

void Engine::loadScene(std::string_view path) {
  PendingScene request;
  request.kind = PendingScene::Kind::Replace;
  request.path = std::string(path);
  queueScene(std::move(request));
}

// Whether `key` will be open once what is already asked for is done (a loadScene before it closes the others)
bool Engine::willBeOpen(const std::string &key) const {
  std::vector<std::string> open;
  for (const EntityManager::Scene &scene : m_entityManager.scenes())
    open.push_back(scene.key);
  for (const PendingScene &request : m_pendingScenes) {
    const std::string pendingKey = SceneSerializer::sceneKey(request.path);
    if (request.kind == PendingScene::Kind::Replace)
      open = {pendingKey};
    else if (request.kind == PendingScene::Kind::Additive)
      open.push_back(pendingKey);
    else
      open.erase(std::remove(open.begin(), open.end(), pendingKey), open.end());
  }
  return std::find(open.begin(), open.end(), key) != open.end();
}

void Engine::loadSceneAdditive(std::string_view path) {
  const std::string key = SceneSerializer::sceneKey(std::string(path));
  if (willBeOpen(key)) {
    LOG_I("[Engine] loadSceneAdditive: %s is already open", std::string(path).c_str());
    return;
  }
  PendingScene request;
  request.kind = PendingScene::Kind::Additive;
  request.path = std::string(path);
  queueScene(std::move(request));
  m_systemManager.getSystem<StreamingSystem>().registerScriptArea(path);
}

void Engine::queueAlwaysArea(const std::string &path) {
  const std::string key = SceneSerializer::sceneKey(path);
  if (willBeOpen(key))
    return;
  PendingScene request;
  request.kind = PendingScene::Kind::Additive;
  request.path = path;
  request.isArea = true;
  queueScene(std::move(request));
}

bool Engine::unloadScene(std::string_view path) {
  const int id = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (id == -1 || m_entityManager.scenes().size() <= 1)
    return false;
  PendingScene request;
  request.kind = PendingScene::Kind::Unload;
  request.path = std::string(path);
  queueScene(std::move(request));
  return true;
}

bool Engine::queueStreamed(PendingScene::Kind kind, const std::string &path, const glm::vec3 &min,
                           const glm::vec3 &max) {
  const std::string key = SceneSerializer::sceneKey(path);
  if (kind == PendingScene::Kind::Additive
          ? willBeOpen(key)
          : (m_entityManager.findSceneByKey(key) == -1 || m_entityManager.scenes().size() <= 1))
    return false;
  PendingScene request;
  request.kind = kind;
  request.path = path;
  request.streamed = true;
  request.isArea = true;
  request.boundsMin = min;
  request.boundsMax = max;
  queueScene(std::move(request));
  return true;
}

float Engine::sceneLoadProgress() {
  if (!isLoadingScene())
    return 1.0f;
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  size_t total = 0, ready = 0;
  for (const PendingScene &scene : m_pendingScenes) {
    if (scene.streamed)
      continue;
    for (const std::string &model : scene.models) {
      ++total;
      if (!resources.isModelPending(model))
        ++ready;
    }
    for (const std::string &texture : scene.textures) {
      ++total;
      if (!resources.isTexturePending(texture))
        ++ready;
    }
    for (const std::string &lightmap : scene.lightmaps) {
      ++total;
      if (!m_systemManager.getSystem<RenderSystem>().lightmaps().isPreloading(lightmap))
        ++ready;
    }
  }
  if (total == 0)
    return 0.0f; // nothing to wait for: the switch is this frame's
  return static_cast<float>(ready) / static_cast<float>(total);
}

void Engine::saveSceneAfter(std::string path, float delaySeconds, bool quitAfter) {
  m_sceneSave = ScreenshotRequest{std::move(path), delaySeconds, quitAfter};
}

void Engine::noteSceneAssets(int scene) {
  m_systemManager.getSystem<ResourceSystem>().noteSceneAssets(
      scene, [this, scene](Entity entity) { return m_entityManager.sceneOf(entity) == scene; });
}

std::vector<int> Engine::noteOpenScenes() {
  std::vector<int> ids;
  for (const EntityManager::Scene &scene : m_entityManager.scenes())
    if (scene.id != m_entityManager.gameSceneId())
      ids.push_back(scene.id);
  for (int id : ids)
    noteSceneAssets(id);
  return ids;
}

void Engine::releaseClosedScenes() {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  // Not while a scene is on its way (it may have found these loaded), the editor is open (it shows assets), or a copy
  // of the scene that can come back refers to them: the wish stays for later
  if (!resources.releaseWanted() || !m_pendingScenes.empty() || m_newScenePending || m_playSnapshot ||
      m_openCheckpoint || !m_undoStack.empty() || !m_redoStack.empty() ||
      m_systemManager.getSystem<EditorUISystem>().m_renderUI)
    return;
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  const ResourceSystem::Released released = resources.releaseUnused(
      [&renderSystem](const std::function<void(GLuint)> &use) { renderSystem.forEachHeldTexture(use); });
  renderSystem.forgetReleasedImpostors(resources);
  if (released.meshes + released.textures > 0)
    LOG_I("[Resources] Let go of %zu models and %zu textures no scene uses", released.meshes, released.textures);
}

// What the scenes looked like when saved, for all but the game layer: they are gone
void Engine::forgetSavedScenes() {
  const int gameId = m_entityManager.gameSceneId();
  for (auto it = m_savedHash.begin(); it != m_savedHash.end();)
    it = (gameId != -1 && it->first == gameId) ? std::next(it) : m_savedHash.erase(it);
  for (auto it = m_unmarkedScenes.begin(); it != m_unmarkedScenes.end();)
    it = (gameId != -1 && *it == gameId) ? std::next(it) : m_unmarkedScenes.erase(it);
}

// The untitled scene of newScene
void Engine::openNewScene() {
  m_lastLoadStreamed = false;
  m_pendingScenes.clear(); // the newer request wins
  m_systemManager.getSystem<StreamingSystem>().reset();
  m_systemManager.getSystem<ScriptSystem>().clearAreaOwnership();
  m_teleportEntity = -1; // a teleport waiting was into the scenes that are gone: no callback
  m_holdingStartup = false;
  m_entityManager.setCreatingRuntime(false); // a scene's own entities, so Save writes them
  const std::vector<int> closing = noteOpenScenes();
  m_systemManager.getSystem<SceneSerializer>().clear(false); // keep Game layer
  m_entityManager.closeAllScenes();
  for (int scene : closing)
    m_systemManager.getSystem<ResourceSystem>().sceneClosed(scene);
  m_systemManager.getSystem<EditorUISystem>().pruneSelection(m_entityManager);
  // Looks down at the origin from a bit above and behind; the light shines from above, a little slanted
  // (the first of them opens the untitled scene)
  const bool needCamera = m_systemManager.getSystem<CameraSystem>().getActiveCamera() == -1;
  createCameraEntity("Camera", glm::vec3(0.0f, 3.0f, 8.0f), 0.0f, -15.0f, 60.0f, needCamera);
  createLightEntity("Sun", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(-0.4f, -1.0f, -0.3f), glm::vec3(1.0f),
                    LightType::Directional, 1.0f, 0.0f, 0.0f);
  setAmbient(glm::vec3(1.0f), 0.2f); // the fill a Light's own ambient used to give
  m_entityManager.setCreatingRuntime(true);
  m_systemManager.getSystem<NavigationSystem>().clear();
  clearDecals(); // as loading a scene does: nothing of the old place is drawn in the new one
  m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  clearHistory();
  forgetSavedScenes();
  markSceneClean(m_entityManager.activeScene());
}

// Whether what the request needs is read and made, so its turn takes little of the frame
bool Engine::isReady(PendingScene &request) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  auto &lightmaps = m_systemManager.getSystem<RenderSystem>().lightmaps();
  if (!request.prepared)
    return false;
  if (!m_deterministic) {
    for (const std::string &model : request.models)
      if (resources.isModelPending(model))
        return false;
    for (const std::string &texture : request.textures)
      if (resources.isTexturePending(texture))
        return false;
    for (const std::string &lightmap : request.lightmaps)
      if (lightmaps.isPreloading(lightmap))
        return false;
  }
  // A few material files per frame, so the frame that creates the entities does not also make their textures
  if (request.streamed && !m_deterministic && !isLoadingScene() && !isHoldingForAreas() &&
      resources.openMaterialFilesAhead(request.materials, request.materialsOpened, MATERIAL_FILES_BUDGET_MS))
    return false;
  if (!request.shapesAsked)
    prepareShapes(request);
  if (request.shapes) {
    if (!m_deterministic && !request.shapes->ready())
      return false;
    m_systemManager.getSystem<PhysicsSystem>().adoptShapes(*request.shapes);
    request.shapes.reset();
  }
  return true;
}

// A streamed area has its own navigation tiles built again (over the next frames), not the whole map
void Engine::updateNavigation(const PendingScene &request) {
  auto &navigation = m_systemManager.getSystem<NavigationSystem>();
  if (request.streamed)
    navigation.queueRebuild(request.boundsMin, request.boundsMax);
  else
    navigation.markDirty();
}

void Engine::unloadPending(const PendingScene &request) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  const std::string key = SceneSerializer::sceneKey(request.path);
  const uint64_t started = SDL_GetTicksNS();
  const auto elapsed = [&] { return static_cast<double>(SDL_GetTicksNS() - started) / 1e6; };
  const int id = m_entityManager.findSceneByKey(key);
  if (id == -1 || m_entityManager.scenes().size() <= 1) {
    LOG_W("[Engine] unloadScene: %s is not open, or is the only scene", request.path.c_str());
    return;
  }
  // An area's unload was decided frames ago: if it has since become the active scene, the focus's, or unsaved,
  // it stays (streaming sees it still open and counts it loaded again)
  if (request.streamed && m_systemManager.getSystem<StreamingSystem>().keepsLoaded(key)) {
    LOG_I("[Streaming] %s stays loaded: it is needed again", request.path.c_str());
    return;
  }
  noteSceneAssets(id);
  m_systemManager.getSystem<SceneSerializer>().unloadScene(id);
  resources.sceneClosed(id);
  if (!isTesting()) { // a Stop brings the scene back, as clean as it was at Play
    m_savedHash.erase(id);
    m_unmarkedScenes.erase(id);
  }
  m_dirtyValid = false;
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  if (cameraSystem.getActiveCamera() == -1) { // it was in the scene that went: the first camera left takes over
    Entity first = -1;
    m_componentManager.forEachComponent<Camera>([&](Entity entity, Camera &) {
      if (m_entityManager.sceneOf(entity) != -1 && (first == -1 || entity < first))
        first = entity;
    });
    if (first != -1)
      cameraSystem.setActiveCamera(first);
  }
  m_systemManager.getSystem<EditorUISystem>().pruneSelection(m_entityManager);
  if (!request.streamed)
    clearHistory();
  const double destroyMs = elapsed();
  updateNavigation(request);
  if (request.streamed)
    LOG_I("[Streaming] %s unloaded: %.2f ms (navigation %.2f ms)", request.path.c_str(), destroyMs,
          elapsed() - destroyMs);
}

void Engine::openPending(PendingScene request) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  auto &serializer = m_systemManager.getSystem<SceneSerializer>();
  const std::string key = SceneSerializer::sceneKey(request.path);
  const uint64_t started = SDL_GetTicksNS();
  const auto elapsed = [&] { return static_cast<double>(SDL_GetTicksNS() - started) / 1e6; };

  // What a scene file holds is the scene's, even when the game loads it while it runs
  const bool additive = request.kind == PendingScene::Kind::Additive;
  if (!request.read->scene) // could not be read, and said why
    return;
  std::optional<SceneSerializer::json> file = std::move(request.read->scene);
  request.read.reset();
  m_entityManager.setCreatingRuntime(false);
  const std::vector<int> closing = additive ? std::vector<int>{} : noteOpenScenes();
  const bool loaded = additive ? serializer.loadAdditive(request.path, std::move(file))
                               : serializer.load(request.path, std::move(file));
  m_entityManager.setCreatingRuntime(true);
  if (!loaded)
    return;
  m_lastLoadStreamed = request.streamed && !isHoldingForAreas();
  m_sceneCame = true;
  for (int scene : closing)
    resources.sceneClosed(scene);
  const int id = m_entityManager.findSceneByKey(key);
  if (id != -1)
    noteSceneAssets(id); // now too: what it has may be gone (an enemy that died) by the time it closes
  if (id != -1)
    applySavedProgress(id); // what the save slot says the game destroyed stays gone
  const double createMs = elapsed();
  if (additive) {
    updateNavigation(request);
  } else {
    m_systemManager.getSystem<StreamingSystem>().reset(); // the areas were of the old level
    m_systemManager.getSystem<ScriptSystem>().clearAreaOwnership();
    m_teleportEntity = -1;
    m_holdingStartup = false;
    m_systemManager.getSystem<NavigationSystem>().clear(); // the map was of the old level
    clearDecals();
    m_camera.applyRememberedFollow();
    forgetSavedScenes();
    applySceneWorld(); // the scene's own areas, before its script hears of the scene (the script's start wins)
    m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  }
  if (!request.streamed)
    clearHistory();
  if (request.streamed && !m_systemManager.getSystem<EditorUISystem>().m_renderUI) {
    m_unmarkedScenes.insert(id);
    m_dirtyValid = false;
  } else {
    markSceneClean(id);
  }
  if (request.streamed)
    LOG_I("[Streaming] %s loaded: %.2f ms (entities and bodies %.2f ms, navigation and bookkeeping %.2f ms)",
          request.path.c_str(), elapsed(), createMs, elapsed() - createMs);
  if (m_app && !request.streamed && !request.isArea) // an app hears of areas through onAreaLoaded (D1)
    m_app->onSceneLoaded(*this, request.path);
  // The game script too, of a scene that replaced the others
  if (!request.streamed && request.kind == PendingScene::Kind::Replace)
    m_systemManager.getSystem<ScriptSystem>().sceneLoaded(request.path);
  // After onSceneLoaded/sceneLoaded: any focus entity spawned or repositioned there is picked up immediately (D3)
  if (!additive) {
    syncSceneWorld();
    beginStartupHold();
  }
  m_systemManager.getSystem<RenderSystem>().prepareSceneShaders(m_componentManager, resources);
  resources.logShaderCompileStats();
}

void Engine::applyPendingScene() {
  if (m_newScenePending) {
    m_newScenePending = false;
    openNewScene();
    return;
  }
  // Waits while the first one's file and models are read in the background; ResourceSystem::update uploads each model
  // as it finishes. Deterministic runs switch on the next frame and wait for the reads there, so the frame does not
  // vary. What a callback asks for in this frame waits for the next one.
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  preparePendingScenes();
  auto &lightmaps = m_systemManager.getSystem<RenderSystem>().lightmaps();
  if (!m_deterministic) { // behind a loading screen as fast as they come, during play a little per frame
    if (m_pendingScenes.empty())
      lightmaps.dropPreloads(); // the scene they were for is not coming any more
    const bool hurry = isLoadingScene() || isHoldingForAreas();
    if (lightmaps.pumpPreloads(hurry ? SIZE_MAX : EngineConfig::TEXTURE_UPLOAD_BUDGET) && !hurry)
      return; // that was this frame's work: an area comes in one of its own
  }
  size_t turns = m_pendingScenes.size();
  while (turns-- > 0 && !m_pendingScenes.empty()) {
    if (!isReady(m_pendingScenes.front()))
      return;
    PendingScene request = std::move(m_pendingScenes.front());
    m_pendingScenes.pop_front();
    if (request.kind == PendingScene::Kind::Unload)
      unloadPending(request);
    else
      openPending(std::move(request));
  }
  if (m_pendingScenes.empty()) { // read for a scene that a newer one replaced, or that did not use them
    resources.dropPreloadedTextures();
    lightmaps.dropPreloads(); // (the Lightmaps of this frame's scenes take theirs when it is drawn)
  }
}

Engine::SceneSnapshot Engine::captureScene() {
  SceneSnapshot snapshot;
  snapshot.components = m_componentManager.snapshot();
  snapshot.entities = m_entityManager;
  snapshot.layers = m_layers;
  snapshot.activeCamera = m_systemManager.getSystem<CameraSystem>().getActiveCamera();
  m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    snapshot.materials.insert(snapshot.materials.end(), model.materialHandles.begin(), model.materialHandles.end());
  });
  return snapshot;
}

void Engine::restoreScene(SceneSnapshot snapshot, bool dropRuntime, bool wholeScenes) {
  m_lastLoadStreamed = false; // shown whole, as a scene that was loaded
  m_componentManager.restore(std::move(snapshot.components));
  m_entityManager.restore(snapshot.entities, wholeScenes);
  if (!wholeScenes) {
    for (Entity entity : snapshot.entities.entities())
      if (!m_entityManager.isAlive(entity))
        m_componentManager.removeAllComponents(entity);
  }
  if (wholeScenes)
    m_layers = snapshot.layers;
  m_dirtyValid = false;
  if (dropRuntime) {
    // What the game had made before Play was in the snapshot (the editor was opened over a running game); it goes
    // now, and the game makes it again when it starts over
    const std::vector<Entity> runtime(m_entityManager.runtimeEntities().begin(),
                                      m_entityManager.runtimeEntities().end());
    for (Entity entity : runtime) {
      m_componentManager.removeAllComponents(entity);
      m_entityManager.destroyEntity(entity);
    }
  }
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  if (snapshot.activeCamera != -1 && m_entityManager.isAlive(snapshot.activeCamera))
    cameraSystem.setActiveCamera(snapshot.activeCamera);
  else
    cameraSystem.removeActiveCamera();
  m_systemManager.getSystem<LightSystem>().rebuild(m_componentManager);
  m_systemManager.getSystem<RenderSystem>().resetCaches();
  m_systemManager.getSystem<PhysicsSystem>().reset();
  // The walls may be back or gone: the navigation map is built again (with its last settings) on the next update
  m_systemManager.getSystem<NavigationSystem>().cancelLinks();
  m_systemManager.getSystem<NavigationSystem>().markDirty();
  auto &editor = m_systemManager.getSystem<EditorUISystem>();
  editor.pruneSelection(m_entityManager);
}

void Engine::refreshPinnedMaterials() {
  std::vector<uint32_t> handles;
  auto add = [&](const SceneSnapshot &snapshot) {
    handles.insert(handles.end(), snapshot.materials.begin(), snapshot.materials.end());
  };
  if (m_playSnapshot)
    add(*m_playSnapshot);
  if (m_openCheckpoint)
    add(m_openCheckpoint->snapshot);
  for (const SceneSnapshot &snapshot : m_undoStack)
    add(snapshot);
  for (const SceneSnapshot &snapshot : m_redoStack)
    add(snapshot);
  auto &resourceSystem = m_systemManager.getSystem<ResourceSystem>();
  resourceSystem.setPinnedMaterials(std::move(handles));
  resourceSystem.collectUnusedMaterials();
}

void Engine::applyPlayModeRequest() {
  if (!m_requestedPlayMode)
    return;
  const PlayMode requested = *m_requestedPlayMode;
  m_requestedPlayMode.reset();

  if (requested == PlayMode::Testing && !isTesting()) {
    // Play: everything as it is now, to come back to. An edit still open is not recorded: the history is not used
    // while testing, and Stop brings back the scene as it is now.
    m_openCheckpoint.reset();
    m_historyRequest.reset();
    m_playSnapshot = std::make_unique<SceneSnapshot>(captureScene());
    m_playSlot = m_systemManager.getSystem<GameProgress>().slot();
    // Its materials stay alive, and count as used: a game changing one during play changes a copy
    refreshPinnedMaterials();
    m_playMode = PlayMode::Testing;
    applySavedProgress(); // the game starts with what the save slot says it destroyed gone (back at Stop)
    beginStartupHold();   // wait for focus's areas if not loaded yet so the player does not fall
    LOG_I("[Engine] Play: %zu entities saved", m_entityManager.count());
    return;
  }

  if (isTesting() && m_playSnapshot) {
    // Pause and resume keep the snapshot; Paused only freezes the test
    if (requested == PlayMode::Paused) {
      m_playMode = PlayMode::Paused;
      return;
    }
    if (requested == PlayMode::Running || requested == PlayMode::Testing) {
      m_playMode = PlayMode::Testing;
      return;
    }
    // Stop: every entity and component back as they were at Play
    SceneSnapshot snapshot = std::move(*m_playSnapshot);
    m_playSnapshot.reset();
    restoreScene(std::move(snapshot), true, true);
    // What the session asked for is moot: the scenes are the ones from Play, and the game starts streaming again itself
    m_pendingScenes.clear();
    m_systemManager.getSystem<StreamingSystem>().reset();
    m_teleportEntity = -1; // a teleport of the session is moot too
    m_holdingStartup = false;
    applySceneWorld(); // the world of the scene restored, as it was when the scene became active
    m_systemManager.getSystem<ScriptSystem>().reset();
    m_systemManager.getSystem<MenuSystem>().closeAll();
    m_systemManager.getSystem<LoadingScreen>().stop();
    m_time.clear();
    m_tween.clear();
    clearDecals();
    // The slot in use at Play, as last written: what the session did and did not write is forgotten
    m_systemManager.getSystem<GameProgress>().reopen(m_playSlot);
    refreshPinnedMaterials();
    LOG_I("[Engine] Stop: %zu entities restored", m_entityManager.count());
    m_playMode = PlayMode::Editing;
    if (m_app)
      m_app->onPlayStopped(*this);
    return;
  }

  // Freezing and unfreezing without a snapshot (Editing <-> Running): pausing a live game is Editing
  if (!isTesting() && requested != PlayMode::Testing)
    m_playMode = requested == PlayMode::Paused ? PlayMode::Editing : requested;
}

void Engine::beginCheckpoint() {
  if (isTesting() || m_openCheckpoint)
    return;
  markUnmarkedScenes();
  m_openCheckpoint = std::make_unique<Checkpoint>(Checkpoint{captureScene(), getSceneSerializer().fingerprint()});
  getSceneSerializer().beginFileJournal(); // prefab files the edit writes belong to the step
  refreshPinnedMaterials();
}

void Engine::endCheckpoint() {
  if (!m_openCheckpoint)
    return;
  const bool applyWorld = m_pendingApplySceneWorld;
  m_pendingApplySceneWorld = false;
  std::unique_ptr<Checkpoint> checkpoint = std::move(m_openCheckpoint);
  checkpoint->snapshot.files = getSceneSerializer().endFileJournal();
  if (checkpoint->fingerprint != getSceneSerializer().fingerprint() || !checkpoint->snapshot.files.empty()) {
    m_redoStack.clear();
    checkpoint->snapshot.sequence = ++m_undoSequence;
    m_undoStack.push_back(std::move(checkpoint->snapshot));
    if (m_undoStack.size() > kMaxUndoSteps)
      m_undoStack.pop_front();
    ++m_editRevision;
  }
  refreshPinnedMaterials();
  if (applyWorld)
    applySceneWorld();
}

void Engine::applyHistoryRequest() {
  if (!m_historyRequest)
    return;
  const bool undoing = *m_historyRequest == HistoryRequest::Undo;
  m_historyRequest.reset();
  // The active scene's world before the step: only a change of it (an undone or redone world edit) starts or stops
  // streaming
  const EntityManager::Scene *activeBefore = m_entityManager.findScene(m_entityManager.activeScene());
  const SceneWorld worldBefore = activeBefore ? activeBefore->world : SceneWorld{};
  // Not in the middle of an edit (a drag would lose its footing), and not while testing
  if (m_openCheckpoint || (undoing ? !canUndo() : !canRedo()))
    return;

  SceneSnapshot target;
  if (undoing) {
    target = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    SceneSnapshot other = captureScene(); // what is about to be replaced is the step the other way
    other.files = target.files;
    other.sequence = target.sequence;
    m_redoStack.push_back(std::move(other));
  } else {
    target = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    SceneSnapshot other = captureScene();
    other.files = target.files;
    other.sequence = target.sequence;
    m_undoStack.push_back(std::move(other));
    if (m_undoStack.size() > kMaxUndoSteps)
      m_undoStack.pop_front();
  }

  // The viewport camera stays where it is (flying around is not an edit), unless it is the camera being edited
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  std::optional<Camera> view;
  if (cameraEntity != -1 && cameraEntity != m_systemManager.getSystem<EditorUISystem>().selectedEntity)
    if (const Camera *camera = m_componentManager.tryGet<Camera>(cameraEntity))
      view = *camera;

  // The prefab files go back first, so the cache is right when the restored instances are next compared with it
  for (const PrefabFileEdit &edit : target.files)
    getSceneSerializer().restorePrefabFile(edit.path, undoing ? edit.before : edit.after);
  restoreScene(std::move(target));
  const EntityManager::Scene *activeAfter = m_entityManager.findScene(m_entityManager.activeScene());
  if ((activeAfter ? activeAfter->world : SceneWorld{}) != worldBefore)
    applySceneWorld();
  ++m_editRevision;
  // Scripts are left alone: their Lua state stays, and ScriptSystem follows the restored Script components
  if (view && cameraSystem.getActiveCamera() == cameraEntity)
    if (Camera *camera = m_componentManager.tryGet<Camera>(cameraEntity)) {
      camera->position = view->position;
      camera->yaw = view->yaw;
      camera->pitch = view->pitch;
      camera->front = view->front;
      camera->up = view->up;
    }
  refreshPinnedMaterials();
  LOG_I("[Engine] %s: %zu entities", undoing ? "Undo" : "Redo", m_entityManager.count());
}

void Engine::clearHistory() {
  m_openCheckpoint.reset();
  m_pendingApplySceneWorld = false;
  getSceneSerializer().endFileJournal();
  m_historyRequest.reset();
  m_undoStack.clear();
  m_redoStack.clear();
  refreshPinnedMaterials();
}

bool Engine::savePrefab(Entity root, std::string_view path) {
  return getSceneSerializer().savePrefab(root, EngineConfig::resolveAsset(std::string(path)));
}

Entity Engine::instantiate(std::string_view path, glm::vec3 position, glm::vec3 rotation) {
  const std::vector<Entity> created = getSceneSerializer().instantiate(EngineConfig::resolveAsset(std::string(path)));
  // The file's roots (a prefab has one) move to `position`; their children follow below
  Entity first = -1;
  for (Entity entity : created) {
    if (has<Parent>(entity))
      continue;
    if (Transform *transform = tryGet<Transform>(entity)) {
      transform->position += position;
      transform->rotation += rotation;
    }
    if (first == -1)
      first = entity;
  }
  m_systemManager.getSystem<TransformSystem>().updateHierarchy(m_componentManager);
  return first;
}

Skybox &Engine::sceneSky() {
  // The setters change the place's own sky: when only the Game layer has one, the place gets one of its own (starting
  // as a copy, so nothing changes on screen) rather than changing the Game layer's, which every later scene would keep
  SceneSkyRank rank = SceneSkyRank::None;
  const Entity found = findSceneSkyEntity(m_componentManager, &m_entityManager, false, &rank);
  if (found != -1 && rank != SceneSkyRank::GameLayer)
    return m_componentManager.get<Skybox>(found);
  if (found != -1) {
    const Skybox copy = m_componentManager.get<Skybox>(found);
    const Entity entity = createEntity();
    addComponent<Name>(entity, "Sky");
    return addComponent<Skybox>(entity, copy);
  }
  const Entity entity = createEntity();
  addComponent<Name>(entity, "Sky");
  Skybox &created = addComponent<Skybox>(entity);
  created.ssr = m_systemManager.getSystem<RenderSystem>().ssrSettings();
  return created;
}

const Skybox *Engine::findSceneSky() { return ::findSceneSky(m_componentManager, &m_entityManager); }

void Engine::setSkyColor(const glm::vec3 &color) { sceneSky().color = color; }

glm::vec3 Engine::skyColor() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->color : glm::vec3(0.0f);
}

void Engine::setFog(const Fog &fog) { sceneSky().fog = fog; }

Fog Engine::fog() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->fog : Fog();
}

void Engine::setVolumetricFog(const VolumetricFog &fog) { sceneSky().volumetricFog = fog; }

VolumetricFog Engine::volumetricFog() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->volumetricFog : VolumetricFog();
}

void Engine::setAmbient(const glm::vec3 &color, float intensity) {
  Skybox &sky = sceneSky();
  sky.ambientColor = color;
  sky.ambientIntensity = intensity;
}

glm::vec3 Engine::ambientColor() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->ambientColor : glm::vec3(1.0f);
}

float Engine::ambientIntensity() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->ambientIntensity : 0.0f;
}

void Engine::setEnvironmentIntensity(float intensity) { sceneSky().environmentIntensity = std::max(intensity, 0.0f); }

float Engine::environmentIntensity() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->environmentIntensity : 1.0f;
}

std::string Engine::savedSceneName() const {
  const EntityManager::Scene *scene = m_entityManager.findScene(m_entityManager.activeScene());
  return scene && !scene->key.empty() ? EngineConfig::relativePath(scene->key) : std::string();
}

std::string Engine::savedSceneOf(Entity entity) const {
  const EntityManager::Scene *scene = m_entityManager.findScene(m_entityManager.sceneOf(entity));
  return scene && !scene->key.empty() ? EngineConfig::relativePath(scene->key) : std::string();
}

void Engine::applySavedProgress(int sceneId) {
  if (m_playMode == PlayMode::Editing)
    return; // the editor edits the scene as its file has it
  const GameProgress &progress = m_systemManager.getSystem<GameProgress>();
  auto &sceneSystem = m_systemManager.getSystem<SceneSystem>();
  auto applyTo = [&](const EntityManager::Scene &scene) {
    if ((sceneId != -1 && scene.id != sceneId) || scene.key.empty())
      return;
    const std::vector<std::string> destroyed = progress.destroyedIn(EngineConfig::relativePath(scene.key));
    if (destroyed.empty())
      return;
    const std::unordered_set<std::string> gone(destroyed.begin(), destroyed.end());
    size_t count = 0;
    for (Entity entity : m_entityManager.entitiesOf(scene.id)) {
      if (!m_entityManager.isAlive(entity)) // went with a parent destroyed before it
        continue;
      const SaveId *saveId = m_componentManager.tryGet<SaveId>(entity);
      if (saveId && gone.count(saveId->id)) {
        sceneSystem.destroyEntity(entity);
        ++count;
      }
    }
    if (count > 0) {
      m_systemManager.getSystem<NavigationSystem>().markDirty();
      LOG_I("[Save] %zu entities of %s stay destroyed (save slot %d)", count, scene.path.c_str(), progress.slot());
    }
  };
  if (const EntityManager::Scene *game = m_entityManager.gameScene())
    applyTo(*game);
  for (const EntityManager::Scene &scene : std::vector<EntityManager::Scene>(m_entityManager.scenes()))
    applyTo(scene);
}

bool Engine::useSaveSlot(int slot) {
  GameProgress &progress = m_systemManager.getSystem<GameProgress>();
  if (slot < 1) {
    LOG_W("[Save] useSaveSlot(%d): slots are numbered from 1", slot);
    return false;
  }
  if (slot == progress.slot())
    return true;
  if (m_autosave)
    progress.writeIfChanged(savedSceneName()); // without autosave, what was not saved is dropped
  if (!progress.useSlot(slot))
    return false;
  applySavedProgress();
  return true;
}

bool Engine::writeSave() {
  const bool data = m_systemManager.getSystem<SaveData>().write();
  GameProgress &progress = m_systemManager.getSystem<GameProgress>();
  const bool slot = progress.slot() < 1 || progress.write(savedSceneName());
  return data && slot;
}
