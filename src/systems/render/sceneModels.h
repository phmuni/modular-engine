#pragma once
// The models a frame may draw, each with where it is, worked out once for all the frame's passes. One that did not move
// since the last frame keeps what was worked out then.

#include "components/transform.h"
#include "foundation/ecs/entityManager.h"
#include <cstddef>
#include <glm/glm.hpp>
#include <vector>

class ComponentManager;
class Mesh;
class ResourceSystem;
struct Model;

struct SceneModel {
  Entity entity = -1;
  Model *model = nullptr;
  const Mesh *mesh = nullptr;
  glm::mat4 matrix{1.0f};
  glm::mat3 normal{1.0f};
  glm::vec3 center{0.0f}; // of its bounding sphere, in the world
  float radius = 0.0f;
  float scale = 1.0f; // the largest along an axis

  void place(Entity of, Model &itsModel, const Mesh &itsMesh, const Transform &where);

private:
  // What the ones above are of
  Transform transform;
  glm::vec4 bounds{0.0f, 0.0f, 0.0f, -1.0f};
};

class SceneModels {
public:
  // Those with a Transform that are not Hidden
  void update(ComponentManager &components, ResourceSystem &resources);

  std::vector<SceneModel>::const_iterator begin() const { return m_models.begin(); }
  std::vector<SceneModel>::const_iterator end() const { return m_models.end(); }

private:
  std::vector<SceneModel> m_models;
};
