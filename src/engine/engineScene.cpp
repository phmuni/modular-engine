// Engine: scenes, prefabs, the sky, fog and ambient light, play mode, undo and redo.

#include "engine/engine.h"
#include "foundation/guarded.h"

#include "components/camera.h"
#include "components/saveId.h"
#include "editor/editorUISystem.h"
#include "engine/gameProgress.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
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
    if (!m_editing.isTesting())
      m_editing.markSceneClean(gameId);
  }
  if (!m_editing.isTesting())
    m_editing.clearHistory();
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  m_systemManager.getSystem<RenderSystem>().prepareSceneShaders(m_componentManager, resources);
  resources.logShaderCompileStats();
  return true;
}

void Engine::unloadGameLayer() {
  const int gameId = m_entityManager.gameSceneId();
  if (gameId == -1)
    return;
  if (!m_editing.isTesting()) {
    m_editing.m_savedHash.erase(gameId);
    m_editing.m_unmarkedScenes.erase(gameId);
  }
  m_systemManager.getSystem<SceneSerializer>().unloadGameLayer();
  m_editing.contentsChanged();
  m_systemManager.getSystem<EditorUISystem>().pruneSelection(m_entityManager);
  if (!m_editing.isTesting())
    m_editing.clearHistory();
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

bool Engine::isLoadingScene() const {
  return std::any_of(m_pendingScenes.begin(), m_pendingScenes.end(), [](const PendingScene &scene) {
    return scene.kind != PendingScene::Kind::Unload && !scene.streamed;
  });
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
          auto scene = Guarded::read(
              "the scene " + path, [&] { return serializer->read(path); }, std::optional<SceneSerializer::json>());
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
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  const auto held = [&renderSystem](const std::function<void(gpu::Texture)> &use) {
    renderSystem.forEachHeldTexture(use);
  };
  resources.releaseUnusedColors(held); // (these are made again from the materials' values, whatever refers to them)
  // Not while a scene is on its way (it may have found these loaded), the editor is open (it shows assets), or a copy
  // of the scene that can come back refers to them: the wish stays for later
  if (!resources.releaseWanted() || !m_pendingScenes.empty() || m_newScenePending || m_editing.m_playSnapshot ||
      m_editing.m_openCheckpoint || !m_editing.m_undoStack.empty() || !m_editing.m_redoStack.empty() ||
      m_systemManager.getSystem<EditorUISystem>().m_renderUI)
    return;
  const ResourceSystem::Released released = resources.releaseUnused(held);
  renderSystem.forgetReleasedImpostors(resources);
  if (released.meshes + released.textures > 0)
    LOG_I("[Resources] Let go of %zu models and %zu textures no scene uses", released.meshes, released.textures);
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
  m_systemManager.getSystem<SceneSystem>().createLightEntity("Sun", glm::vec3(0.0f, 10.0f, 0.0f),
                                                             glm::vec3(-0.4f, -1.0f, -0.3f), glm::vec3(1.0f),
                                                             LightType::Directional, 1.0f, 0.0f, 0.0f);
  graphics().setAmbient(glm::vec3(1.0f), 0.2f); // the fill a Light's own ambient used to give
  m_entityManager.setCreatingRuntime(true);
  m_systemManager.getSystem<NavigationSystem>().clear();
  clearDecals(); // as loading a scene does: nothing of the old place is drawn in the new one
  m_systemManager.getSystem<CameraSystem>().setEditorView(std::nullopt);
  m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  m_editing.clearHistory();
  m_editing.forgetSavedScenes();
  m_editing.markSceneClean(m_entityManager.activeScene());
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
  if (!m_editing.isTesting()) { // a Stop brings the scene back, as clean as it was at Play
    m_editing.m_savedHash.erase(id);
    m_editing.m_unmarkedScenes.erase(id);
  }
  m_editing.contentsChanged();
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
    m_editing.clearHistory();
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
    m_systemManager.getSystem<CameraSystem>().setEditorView(std::nullopt); // where it was in the old level
    m_camera.applyRememberedFollow();
    m_editing.forgetSavedScenes();
    m_streaming
        .applySceneWorld(); // the scene's own areas, before its script hears of the scene (the script's start wins)
    m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  }
  if (!request.streamed)
    m_editing.clearHistory();
  if (request.streamed && !m_systemManager.getSystem<EditorUISystem>().m_renderUI) {
    m_editing.m_unmarkedScenes.insert(id);
    m_editing.contentsChanged();
  } else {
    m_editing.markSceneClean(id);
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
    m_streaming.syncSceneWorld();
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

void Engine::applySavedProgress(int sceneId) {
  if (m_editing.m_playMode == EngineEditing::PlayMode::Editing)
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
