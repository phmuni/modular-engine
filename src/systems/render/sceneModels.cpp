#include "systems/render/sceneModels.h"
#include "components/modelMatrix.h"
#include "systems/render/renderHelpers.h"
#include "systems/render/resourceSystem.h"

void SceneModel::place(Entity of, Model &itsModel, const Mesh &itsMesh, const Transform &where) {
  entity = of;
  model = &itsModel;
  mesh = &itsMesh;
  const glm::vec4 sphere(itsMesh.getBoundsCenter(), itsMesh.getBoundsRadius());
  if (transform == where && bounds == sphere)
    return; // whichever model was here before: all that follows is only of these two
  transform = where;
  bounds = sphere;
  matrix = modelMatrixOf(where);
  normal = calculateNormalMatrix(matrix);
  center = glm::vec3(matrix * glm::vec4(glm::vec3(sphere), 1.0f));
  scale = maxScaleOf(matrix);
  radius = sphere.w * scale;
}

void SceneModels::update(ComponentManager &components, ResourceSystem &resources) {
  size_t count = 0;
  components.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = components.tryGet<Transform>(entity);
    if (!transform || components.has<Hidden>(entity)) {
      model.lodLevel = 0;
      model.drawnAsImpostor = false;
      model.impostorFade = 0.0f;
      return;
    }
    if (count == m_models.size())
      m_models.emplace_back();
    m_models[count++].place(entity, model, resources.getMesh(model.meshHandle), *transform);
  });
  m_models.resize(count);
}
