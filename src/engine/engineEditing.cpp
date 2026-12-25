// EngineEditing: Play and Stop, undo and redo, the debug views and the MCP server. See engineEditing.h.

#include "engine/engine.h"

#include "components/camera.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/model.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "engine/engineEditing.h"
#include "engine/gameProgress.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/typeName.h"
#include "mcp/mcpService.h"
#include "scripting/scriptSystem.h"
#include "systems/ai/behaviorSystem.h"
#include "systems/animation/animationSystem.h"
#include "systems/animation/pairSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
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

EngineEditing::EngineEditing(Engine &engine) : m_engine(engine) {}
EngineEditing::~EngineEditing() = default;

void EngineEditing::newScene() { m_engine.m_newScenePending = true; }

const std::deque<ReflectedComponent> &EngineEditing::reflectedComponents() const {
  return m_engine.m_reflectedComponents;
}

bool EngineEditing::startMcp(int port) {
  if (!m_mcp)
    m_mcp = std::make_unique<McpService>(m_engine);
  if (m_mcp->running())
    return true;
  return m_mcp->start(port);
}

void EngineEditing::stopMcp() {
  if (m_mcp)
    m_mcp->stop();
}

int EngineEditing::mcpPort() const { return m_mcp && m_mcp->running() ? m_mcp->port() : 0; }

bool EngineEditing::removeAnimationClips(Entity entity, const std::string &file) {
  const Model *model = m_engine.tryGet<Model>(entity);
  MeshAnimation *animation =
      model ? m_engine.m_systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).editAnimation() : nullptr;
  if (!animation || !ClipSharing::removeFrom(*animation, file))
    return false;
  m_engine.m_systemManager.getSystem<AnimationSystem>().clipsChanged();
  return true;
}

void EngineEditing::setLocalTransform(Entity entity, const Transform &local) {
  m_engine.m_systemManager.getSystem<TransformSystem>().setLocalTransform(m_engine.m_componentManager, entity, local);
}

Entity EngineEditing::createTerrain(std::string_view name, const glm::vec3 &position, float size, float height,
                                    int samples) {
  const Entity entity =
      m_engine.entities().create(std::string(name)).withTransform(position).withComponent<Terrain>().build();
  if (entity == -1)
    return -1;
  Terrain &ground = m_engine.get<Terrain>(entity);
  ground.size = std::clamp(size, 1.0f, 16384.0f);
  ground.height = std::clamp(height, 0.1f, 4096.0f);
  ground.data = std::make_shared<TerrainData>(samples);
  ground.path = m_engine.getSceneSerializer().freeTerrainPath(); // written when the scene is saved
  return entity;
}

Entity EngineEditing::moveLightToChild(Entity entity) {
  if (isTesting() || !m_engine.entity(entity).valid() || !m_engine.has<Light>(entity) ||
      !m_engine.has<Transform>(entity))
    return -1;
  const bool ownStep = !m_openCheckpoint; // the click on the editor's button has one open already
  if (ownStep)
    beginCheckpoint();
  Light light = m_engine.get<Light>(entity);
  const Transform parent = m_engine.get<Transform>(entity);
  Transform local;
  // The offset is not scaled with the entity, and a child's place is
  const glm::vec3 scale = parent.scale;
  for (int axis = 0; axis < 3; ++axis)
    local.position[axis] = std::abs(scale[axis]) > 1e-6f ? light.position[axis] / scale[axis] : 0.0f;
  const glm::vec3 place = lightWorldPosition(light, &parent), direction = lightWorldDirection(light, &parent);
  light.position = glm::vec3(0.0f);

  auto &lights = m_engine.m_systemManager.getSystem<LightSystem>();
  lights.destroyLight(entity);
  m_engine.m_componentManager.removeComponent<Light>(entity);
  const std::string name = m_engine.entity(entity).name();
  const Entity child = m_engine.entities()
                           .create(name.empty() ? "Light" : name + " Light")
                           .withTransform(parent.position)
                           .withLight(light)
                           .build();
  m_engine.m_systemManager.getSystem<TransformSystem>().setParent(m_engine.m_componentManager, child, entity);
  setLocalTransform(child, local);
  // A parent that is mirrored or flat gives its child another rotation, or no place for the offset: the light makes up
  // for the difference
  const Transform now = m_engine.get<Transform>(child);
  Light &moved = m_engine.get<Light>(child);
  if (glm::distance(lightWorldPosition(moved, &now), place) > 1e-3f)
    moved.position = lightLocalPosition(place, now);
  if (glm::distance(lightWorldDirection(moved, &now), direction) > 1e-3f)
    moved.direction = lightLocalDirection(direction, now);
  if (ownStep)
    endCheckpoint();
  return child;
}

EngineEditing::SceneSnapshot EngineEditing::captureScene() {
  SceneSnapshot snapshot;
  snapshot.components = m_engine.m_componentManager.snapshot();
  snapshot.entities = m_engine.m_entityManager;
  snapshot.layers = m_engine.m_layers;
  snapshot.activeCamera = m_engine.m_systemManager.getSystem<CameraSystem>().getActiveCamera();
  m_engine.m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    snapshot.materials.insert(snapshot.materials.end(), model.materialHandles.begin(), model.materialHandles.end());
  });
  return snapshot;
}

void EngineEditing::restoreScene(SceneSnapshot snapshot, bool dropRuntime, bool wholeScenes) {
  m_engine.m_lastLoadStreamed = false; // shown whole, as a scene that was loaded
  m_engine.m_componentManager.restore(std::move(snapshot.components));
  m_engine.m_entityManager.restore(snapshot.entities, wholeScenes);
  if (!wholeScenes) {
    for (Entity entity : snapshot.entities.entities())
      if (!m_engine.m_entityManager.isAlive(entity))
        m_engine.m_componentManager.removeAllComponents(entity);
  }
  if (wholeScenes)
    m_engine.m_layers = snapshot.layers;
  m_dirtyValid = false;
  if (dropRuntime) {
    // What the game had made before Play was in the snapshot (the editor was opened over a running game); it goes
    // now, and the game makes it again when it starts over
    const std::vector<Entity> runtime(m_engine.m_entityManager.runtimeEntities().begin(),
                                      m_engine.m_entityManager.runtimeEntities().end());
    for (Entity entity : runtime) {
      m_engine.m_componentManager.removeAllComponents(entity);
      m_engine.m_entityManager.destroyEntity(entity);
    }
  }
  auto &cameraSystem = m_engine.m_systemManager.getSystem<CameraSystem>();
  if (snapshot.activeCamera != -1 && m_engine.m_entityManager.isAlive(snapshot.activeCamera))
    cameraSystem.setActiveCamera(snapshot.activeCamera);
  else
    cameraSystem.removeActiveCamera();
  m_engine.m_systemManager.getSystem<LightSystem>().rebuild(m_engine.m_componentManager);
  m_engine.m_systemManager.getSystem<RenderSystem>().resetCaches();
  m_engine.m_systemManager.getSystem<PairSystem>().reset();
  m_engine.m_systemManager.getSystem<PhysicsSystem>().reset();
  // The walls may be back or gone: the navigation map is built again (with its last settings) on the next update
  m_engine.m_systemManager.getSystem<NavigationSystem>().cancelLinks();
  m_engine.m_systemManager.getSystem<NavigationSystem>().markDirty();
  auto &editor = m_engine.m_systemManager.getSystem<EditorUISystem>();
  editor.pruneSelection(m_engine.m_entityManager);
}

void EngineEditing::refreshPinnedMaterials() {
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
  auto &resourceSystem = m_engine.m_systemManager.getSystem<ResourceSystem>();
  resourceSystem.setPinnedMaterials(std::move(handles));
  resourceSystem.collectUnusedMaterials();
}

void EngineEditing::applyPlayModeRequest() {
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
    m_playView = m_engine.m_systemManager.getSystem<CameraSystem>().editorView();
    m_playSlot = m_engine.m_systemManager.getSystem<GameProgress>().slot();
    // Its materials stay alive, and count as used: a game changing one during play changes a copy
    refreshPinnedMaterials();
    m_playMode = PlayMode::Testing;
    m_engine.applySavedProgress(); // the game starts with what the save slot says it destroyed gone (back at Stop)
    m_engine.beginStartupHold();   // wait for focus's areas if not loaded yet so the player does not fall
    LOG_I("[Engine] Play: %zu entities saved", m_engine.m_entityManager.count());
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
    m_engine.m_pendingScenes.clear();
    m_engine.m_systemManager.getSystem<StreamingSystem>().reset();
    m_engine.m_teleportEntity = -1; // a teleport of the session is moot too
    m_engine.m_holdingStartup = false;
    m_engine.m_streaming.applySceneWorld(); // the world of the scene restored, as it was when the scene became active
    m_engine.m_systemManager.getSystem<ScriptSystem>().reset();
    m_engine.m_systemManager.getSystem<BehaviorSystem>().reset();
    m_engine.m_systemManager.getSystem<MenuSystem>().closeAll();
    m_engine.m_input.cancelRebind();
    m_engine.m_systemManager.getSystem<LoadingScreen>().stop();
    m_engine.m_time.clear();
    m_engine.m_tween.clear();
    m_engine.clearDecals();
    // The slot in use at Play, as last written: what the session did and did not write is forgotten
    m_engine.m_systemManager.getSystem<GameProgress>().reopen(m_playSlot);
    refreshPinnedMaterials();
    LOG_I("[Engine] Stop: %zu entities restored", m_engine.m_entityManager.count());
    m_playMode = PlayMode::Editing;
    m_engine.m_systemManager.getSystem<CameraSystem>().setEditorView(std::exchange(m_playView, std::nullopt));
    if (m_engine.m_app)
      m_engine.m_app->onPlayStopped(m_engine);
    return;
  }

  // Freezing and unfreezing without a snapshot (Editing <-> Running): pausing a live game is Editing
  if (!isTesting() && requested != PlayMode::Testing)
    m_playMode = requested == PlayMode::Paused ? PlayMode::Editing : requested;
}

void EngineEditing::beginCheckpoint() {
  if (isTesting() || m_openCheckpoint)
    return;
  markUnmarkedScenes();
  m_openCheckpoint =
      std::make_unique<Checkpoint>(Checkpoint{captureScene(), m_engine.getSceneSerializer().fingerprint()});
  m_engine.getSceneSerializer().beginFileJournal(); // prefab files the edit writes belong to the step
  refreshPinnedMaterials();
}

void EngineEditing::endCheckpoint() {
  if (!m_openCheckpoint)
    return;
  const bool applyWorld = m_pendingApplySceneWorld;
  m_pendingApplySceneWorld = false;
  std::unique_ptr<Checkpoint> checkpoint = std::move(m_openCheckpoint);
  checkpoint->snapshot.files = m_engine.getSceneSerializer().endFileJournal();
  if (checkpoint->fingerprint != m_engine.getSceneSerializer().fingerprint() || !checkpoint->snapshot.files.empty()) {
    m_redoStack.clear();
    checkpoint->snapshot.sequence = ++m_undoSequence;
    m_undoStack.push_back(std::move(checkpoint->snapshot));
    if (m_undoStack.size() > kMaxUndoSteps)
      m_undoStack.pop_front();
    ++m_editRevision;
  }
  refreshPinnedMaterials();
  if (applyWorld)
    m_engine.m_streaming.applySceneWorld();
}

void EngineEditing::applyHistoryRequest() {
  if (!m_historyRequest)
    return;
  const bool undoing = *m_historyRequest == HistoryRequest::Undo;
  m_historyRequest.reset();
  // The active scene's world before the step: only a change of it (an undone or redone world edit) starts or stops
  // streaming
  const EntityManager::Scene *activeBefore = m_engine.m_entityManager.findScene(m_engine.m_entityManager.activeScene());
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

  // A camera flown in the running game (the free camera) stays where it is, unless it is the camera being edited:
  // flying around is not an edit. While editing it is a view apart that flies (CameraSystem::movableView), and the
  // scene's camera is as edited as the rest.
  auto &cameraSystem = m_engine.m_systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  std::optional<Camera> view;
  if (!isFrozen() && cameraEntity != -1 &&
      cameraEntity != m_engine.m_systemManager.getSystem<EditorUISystem>().selectedEntity)
    if (const Camera *camera = m_engine.m_componentManager.tryGet<Camera>(cameraEntity))
      view = *camera;

  // The prefab files go back first, so the cache is right when the restored instances are next compared with it
  for (const PrefabFileEdit &edit : target.files)
    m_engine.getSceneSerializer().restorePrefabFile(edit.path, undoing ? edit.before : edit.after);
  restoreScene(std::move(target));
  const EntityManager::Scene *activeAfter = m_engine.m_entityManager.findScene(m_engine.m_entityManager.activeScene());
  if ((activeAfter ? activeAfter->world : SceneWorld{}) != worldBefore)
    m_engine.m_streaming.applySceneWorld();
  ++m_editRevision;
  // Scripts are left alone: their Lua state stays, and ScriptSystem follows the restored Script components
  if (view && cameraSystem.getActiveCamera() == cameraEntity)
    if (Camera *camera = m_engine.m_componentManager.tryGet<Camera>(cameraEntity)) {
      camera->position = view->position;
      camera->yaw = view->yaw;
      camera->pitch = view->pitch;
      camera->front = view->front;
      camera->up = view->up;
    }
  refreshPinnedMaterials();
  LOG_I("[Engine] %s: %zu entities", undoing ? "Undo" : "Redo", m_engine.m_entityManager.count());
}

void EngineEditing::clearHistory() {
  m_openCheckpoint.reset();
  m_pendingApplySceneWorld = false;
  m_engine.getSceneSerializer().endFileJournal();
  m_historyRequest.reset();
  m_undoStack.clear();
  m_redoStack.clear();
  refreshPinnedMaterials();
}

void EngineEditing::setSsaoDebugView(bool enabled) {
  m_engine.m_systemManager.getSystem<RenderSystem>().setSsaoDebugView(enabled);
}

bool EngineEditing::ssaoDebugView() { return m_engine.m_systemManager.getSystem<RenderSystem>().ssaoDebugView(); }

void EngineEditing::setSsrDebugView(bool enabled) {
  m_engine.m_systemManager.getSystem<RenderSystem>().setSsrDebugView(enabled);
}

bool EngineEditing::ssrDebugView() { return m_engine.m_systemManager.getSystem<RenderSystem>().ssrDebugView(); }

void EngineEditing::setOcclusionDebugView(bool enabled) {
  m_engine.m_systemManager.getSystem<RenderSystem>().setOcclusionDebugView(enabled);
}

bool EngineEditing::occlusionDebugView() {
  return m_engine.m_systemManager.getSystem<RenderSystem>().occlusionDebugView();
}

void EngineEditing::setLightHeatMap(bool enabled) {
  m_engine.m_systemManager.getSystem<RenderSystem>().setLightHeatMap(enabled);
}

bool EngineEditing::lightHeatMap() { return m_engine.m_systemManager.getSystem<RenderSystem>().lightHeatMap(); }
