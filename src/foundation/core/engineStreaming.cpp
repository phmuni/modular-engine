// Engine: streaming of scenes by distance (see systems/streamingSystem.h) and the bounds of a scene.

#include "foundation/core/engine.h"

#include "components/model.h"
#include "components/transform.h"
#include "rendering/resources/mesh.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include "systems/transformSystem.h"
#include <limits>

bool Engine::startStreaming(std::string_view worldPath, Entity focus) {
  return m_systemManager.getSystem<StreamingSystem>().start(worldPath, focus);
}

void Engine::stopStreaming(bool unloadAreas) { m_systemManager.getSystem<StreamingSystem>().stop(unloadAreas); }

bool Engine::isStreaming() const { return m_systemManager.getSystem<StreamingSystem>().isActive(); }

void Engine::setStreamingFocus(Entity focus) { m_systemManager.getSystem<StreamingSystem>().setFocus(focus); }

std::vector<StreamingArea> Engine::streamingAreas() const {
  return m_systemManager.getSystem<StreamingSystem>().areas();
}

const std::string &Engine::streamingError() const { return m_systemManager.getSystem<StreamingSystem>().error(); }

StreamingWorld Engine::streamingWorld() const { return m_systemManager.getSystem<StreamingSystem>().world(); }

const std::string &Engine::streamingWorldPath() const {
  return m_systemManager.getSystem<StreamingSystem>().worldPath();
}

bool Engine::setStreamingWorld(const StreamingWorld &world, std::string *error) {
  return m_systemManager.getSystem<StreamingSystem>().setWorld(world, error);
}

void Engine::onAreaLoaded(std::function<void(const std::string &)> listener) {
  m_systemManager.getSystem<StreamingSystem>().onAreaLoaded(std::move(listener));
}

void Engine::onAreaUnloaded(std::function<void(const std::string &)> listener) {
  m_systemManager.getSystem<StreamingSystem>().onAreaUnloaded(std::move(listener));
}

std::optional<std::pair<glm::vec3, glm::vec3>> Engine::sceneBounds(std::string_view path) {
  const int scene = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1)
    return std::nullopt;
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = m_systemManager.getSystem<TransformSystem>();
  glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
  bool any = false;
  for (Entity entity : m_entityManager.entitiesOf(scene)) {
    const Model *model = tryGet<Model>(entity);
    const Transform *transform = tryGet<Transform>(entity);
    if (!model || !transform)
      continue;
    const Mesh &mesh = resources.getMesh(model->meshHandle);
    const glm::mat4 matrix = transformSystem.calculateModelMatrix(*transform);
    // The eight corners of the model's own box, in the world, boxed along its axes
    for (int corner = 0; corner < 8; ++corner) {
      const glm::vec3 local(corner & 1 ? mesh.getBoundsMax().x : mesh.getBoundsMin().x,
                            corner & 2 ? mesh.getBoundsMax().y : mesh.getBoundsMin().y,
                            corner & 4 ? mesh.getBoundsMax().z : mesh.getBoundsMin().z);
      const glm::vec3 world = glm::vec3(matrix * glm::vec4(local, 1.0f));
      low = glm::min(low, world);
      high = glm::max(high, world);
    }
    any = true;
  }
  if (!any)
    return std::nullopt;
  return std::make_pair(low, high);
}

void Engine::pinStreamingArea(std::string_view scene, bool pinned) {
  m_systemManager.getSystem<StreamingSystem>().pin(scene, pinned);
}

bool Engine::isStreamingAreaPinned(std::string_view scene) const {
  return m_systemManager.getSystem<StreamingSystem>().isPinned(scene);
}
