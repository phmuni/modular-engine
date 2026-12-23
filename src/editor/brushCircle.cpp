#include "editor/brushCircle.h"

#include "components/camera.h"
#include "editor/editorView.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/app/cameraSystem.h"
#include <glm/gtc/constants.hpp>

std::optional<glm::mat4> viewToClip(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return std::nullopt;
  return cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
}

void drawBrushCircle(const EditorView &view, const std::optional<glm::mat4> &toClip,
                     const std::function<glm::vec3(float)> &at, unsigned color) {
  if (!toClip)
    return;
  constexpr int kSegments = 64;
  for (int i = 0; i < kSegments; ++i) {
    const glm::vec4 from = *toClip * glm::vec4(at(glm::two_pi<float>() * i / kSegments), 1.0f);
    const glm::vec4 to = *toClip * glm::vec4(at(glm::two_pi<float>() * (i + 1) / kSegments), 1.0f);
    if (from.w > 0.01f && to.w > 0.01f)
      ImGui::GetBackgroundDrawList()->AddLine(view.fromClip(from), view.fromClip(to), color, 2.0f);
  }
}
