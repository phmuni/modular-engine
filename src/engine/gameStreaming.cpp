// The game API for streaming: see gameStreaming.h.

#include "engine/gameStreaming.h"

#include "components/name.h"
#include "engine/engine.h"
#include "foundation/logger.h"
#include "systems/scene/sceneSerializer.h"

StreamingSystem &GameStreaming::system() const { return m_engine.getSystemManager().getSystem<StreamingSystem>(); }

// A switch of the active scene made since the last frame is applied first: the call made after it wins (the override)
bool GameStreaming::start(std::string_view worldPath, Entity focus) {
  syncSceneWorld();
  m_worldFromScene = false; // the script's (or the editor's) world: a later switch to a scene without one keeps it
  return system().start(worldPath, focus);
}

void GameStreaming::stop(bool unloadAreas) {
  syncSceneWorld();
  m_worldFromScene = false;
  system().stop(unloadAreas);
}

bool GameStreaming::load(std::string_view scene) { return system().loadArea(scene); }
bool GameStreaming::unload(std::string_view scene) { return system().unloadArea(scene); }

bool GameStreaming::isActive() const { return system().isActive(); }
void GameStreaming::setFocus(Entity focus) { system().setFocus(focus); }
std::vector<StreamingArea> GameStreaming::areas() const { return system().areas(); }

const std::string &GameStreaming::error() const { return system().error(); }
void GameStreaming::onAreaLoaded(std::function<void(const std::string &)> listener) {
  system().onAreaLoaded(std::move(listener));
}

void GameStreaming::onAreaUnloaded(std::function<void(const std::string &)> listener) {
  system().onAreaUnloaded(std::move(listener));
}

void GameStreaming::applySceneWorld() {
  m_worldScene = m_engine.m_entityManager.activeScene();
  const EntityManager::Scene *active = m_engine.m_entityManager.findScene(m_worldScene);
  StreamingSystem &streaming = system();
  if (!active || !active->world.hasStreaming()) {
    // A scene without areas/world ends the streaming a scene started (what is loaded stays open, as a scene switch
    // leaves it). One a script or the editor started keeps going: the explicit call wins until a scene with its own
    // areas becomes active.
    if (streaming.isActive() && m_worldFromScene)
      streaming.reset();
    m_worldFromScene = false;
    return;
  }
  // The focus by name: the scene's own entity first, then the Game layer (e.g. Knight), else any (runtime). One not
  // there yet is looked for again while the world runs (syncSceneWorld); the camera measures until then.
  m_worldFocusName = active->world.focus;
  Entity focus = -1;
  if (!m_worldFocusName.empty()) {
    for (Entity entity : m_engine.m_entityManager.entitiesOf(active->id)) {
      const Name *name = m_engine.tryGet<Name>(entity);
      if (name && name->name == m_worldFocusName) {
        focus = entity;
        break;
      }
    }
    if (focus == -1 && m_engine.m_entityManager.gameSceneId() != -1) {
      for (Entity entity : m_engine.m_entityManager.entitiesOf(m_engine.m_entityManager.gameSceneId())) {
        const Name *name = m_engine.tryGet<Name>(entity);
        if (name && name->name == m_worldFocusName) {
          focus = entity;
          break;
        }
      }
    }
    if (focus == -1)
      focus = m_engine.find(m_worldFocusName).id();
    if (focus == -1)
      LOG_I("[Streaming] %s: no entity named %s yet; the active camera measures the world until there is one",
            active->path.c_str(), m_worldFocusName.c_str());
  }
  // The same legacy world already streaming keeps its areas (and its pins): only the focus is set.
  if (streaming.isActive() && !active->world.world.empty() && !streaming.worldPath().empty() &&
      SceneSerializer::sceneKey(streaming.worldPath()) == SceneSerializer::sceneKey(active->world.world)) {
    streaming.setFocus(focus);
    m_worldFromScene = true;
    return;
  }
  // The previous scene's streaming ends even when this one cannot start, so it does not keep streaming under another
  if (streaming.isActive() && m_worldFromScene)
    streaming.reset();
  if (!active->world.areas.empty())
    m_worldFromScene = streaming.startFromScene(active->world, focus);
  else
    m_worldFromScene = streaming.start(active->world.world, focus);
}

void GameStreaming::syncSceneWorld() {
  if (m_engine.m_entityManager.activeScene() != m_worldScene) {
    applySceneWorld();
    return;
  }
  // The scene's focus not there (spawned later, deleted, undone): looked for again every frame while holding startup
  // (or every 15 frames otherwise). Once found, set it and start/refresh the startup hold if needed (D3).
  StreamingSystem &streaming = system();
  if (!m_worldFromScene || m_worldFocusName.empty() || !streaming.isActive() ||
      m_engine.m_entityManager.isAlive(streaming.focus()))
    return;
  if (!m_engine.m_holdingStartup && ++m_worldFocusFrames % 15 != 0)
    return;
  const Entity focus = m_engine.find(m_worldFocusName).id();
  if (focus != -1) {
    streaming.setFocus(focus);
    if (!m_engine.isTeleporting())
      m_engine.beginStartupHold();
  }
}
