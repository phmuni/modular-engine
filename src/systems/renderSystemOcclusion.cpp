// RenderSystem's occlusion culling: which models hide others this frame, and which are hidden (see setOcclusionCulling
// and OcclusionBuffer).

#include "components/characterController.h"
#include "foundation/core/sortKey.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/navAgent.h"
#include "components/rigidBody.h"
#include "foundation/core/config.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/transformSystem.h"
#include <chrono>

namespace {
// One model drawn this frame, with what the occlusion test needs
struct OcclusionItem {
  Entity entity;
  const Mesh *mesh;
  const Model *model;
  glm::mat4 matrix;
  glm::vec3 center; // the world bounding sphere
  float radius;
  float distance; // from the camera, along the view
  bool occluder;
  bool occludable;
};

bool sphereInFrustum(const glm::vec4 *planes, const glm::vec3 &center, float radius) {
  for (int i = 0; i < 6; ++i)
    if (glm::dot(glm::vec3(planes[i]), center) + planes[i].w < -radius)
      return false;
  return true;
}
} // namespace

void RenderSystem::updateOcclusion(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                   TransformSystem &transformSystem, const glm::mat4 &view,
                                   const glm::mat4 &projection, const glm::vec4 *frustumPlanes) {
  m_occlusionStats = {};
  m_occluded.clear();
  if (!m_occlusionEnabled)
    return;
  const auto start = std::chrono::steady_clock::now();
  if (!m_occlusionBuffer.begin(view, projection, EngineConfig::CAMERA_NEAR))
    return;
  m_occlusionStats.active = true;

  std::vector<OcclusionItem> items;
  Entity highest = -1;
  const float halfHeightScale = projection[1][1];
  const bool customShaders = resourceSystem.hasCustomShaders();
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (componentManager.has<Hidden>(entity) || !componentManager.has<Transform>(entity))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    if (!mesh.isLoaded())
      return;
    const glm::mat4 matrix = transformSystem.calculateModelMatrix(componentManager.get<Transform>(entity));
    const glm::vec3 center = glm::vec3(matrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    const float scale = glm::sqrt(glm::max(glm::max(glm::dot(glm::vec3(matrix[0]), glm::vec3(matrix[0])),
                                                    glm::dot(glm::vec3(matrix[1]), glm::vec3(matrix[1]))),
                                           glm::dot(glm::vec3(matrix[2]), glm::vec3(matrix[2]))));
    const float radius = mesh.getBoundsRadius() * scale;
    if (!sphereInFrustum(frustumPlanes, center, radius))
      return; // frustum culling's: nothing to hide, and too far to the side to cover anything

    // A part with a custom shader may move its vertices or cut holes: it neither hides nor is hidden
    bool custom = false, opaque = model.opacity >= 1.0f;
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resourceSystem.getMaterial(handle);
      custom = custom || (customShaders && resourceSystem.customShaderForHandle(material.getShaderHandle()));
      opaque = opaque && material.getAlphaMode() == AlphaMode::Opaque;
    }
    const float distance = -(view * glm::vec4(center, 1.0f)).z;

    bool occluder = false;
    const bool drawable =
        opaque && !custom && !mesh.isSkinned() && !model.hasHiddenParts() && !mesh.getCollisionIndices().empty();
    if (drawable && model.occluder != OccluderMode::Never && model.farState == FarState::None) {
      if (model.occluder == OccluderMode::Always) {
        occluder = true;
      } else {
        bool still = true;
        for (Entity at = entity; at != -1 && still; at = transformSystem.getParent(componentManager, at)) {
          if (const RigidBody *body = componentManager.tryGet<RigidBody>(at); body && body->type != BodyType::Static)
            still = false;
          if (componentManager.has<CharacterController>(at) || componentManager.has<NavAgent>(at))
            still = false;
        }
        const bool tooMany = mesh.getCollisionIndices().size() / 3 > static_cast<size_t>(kMaxAutoOccluderTriangles);
        // Big on screen, or so near that the camera is in (or next to) its bounds
        const bool big = distance <= radius || radius / distance * halfHeightScale >= kMinOccluderScreenSize;
        occluder = still && !tooMany && big;
      }
    }
    const bool occludable = model.occludable && !custom;
    if (!occluder && !occludable)
      return;
    items.push_back({entity, &mesh, &model, matrix, center, radius, distance, occluder, occludable});
    highest = std::max(highest, entity);
  });

  auto uploadDebugTexture = [&] {
    if (!m_occlusionDebugView)
      return;
    m_occlusionBuffer.debugImage(m_occlusionImage);
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    if (!m_occlusionDebugTexture) {
      glGenTextures(1, &m_occlusionDebugTexture);
      glBindTexture(GL_TEXTURE_2D, m_occlusionDebugTexture);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
      glBindTexture(GL_TEXTURE_2D, m_occlusionDebugTexture);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_occlusionBuffer.width(), m_occlusionBuffer.height(), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, m_occlusionImage.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
  };

  // The occluders nearest first, as many as the triangle budget allows
  std::vector<const OcclusionItem *> occluders;
  for (const OcclusionItem &item : items)
    if (item.occluder)
      occluders.push_back(&item);
  if (occluders.empty()) {
    m_occlusionStats.milliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    uploadDebugTexture();
    return;
  }
  std::sort(occluders.begin(), occluders.end(),
            [](const OcclusionItem *a, const OcclusionItem *b) { return sortKey(a->distance) < sortKey(b->distance); });
  int budget = kMaxOccluderTriangles;
  for (const OcclusionItem *item : occluders) {
    const int triangles = static_cast<int>(item->mesh->getCollisionIndices().size() / 3);
    if (triangles > budget)
      continue;
    budget -= triangles;
    const int drawn = m_occlusionBuffer.addTriangles(item->matrix, item->mesh->getCollisionVertices(),
                                                     item->mesh->getCollisionIndices());
    ++m_occlusionStats.occluders;
    m_occlusionStats.occluderTriangles += drawn;
  }
  m_occlusionBuffer.finish();

  m_occluded.assign(static_cast<size_t>(highest) + 1, 0);
  for (const OcclusionItem &item : items) {
    if (!item.occludable)
      continue;
    // The box that holds the model: its bounds in the model's own space, moved to the world. A skinned model may reach
    // outside its rest pose's bounds (the frustum test already trusts the sphere), so it is held by its sphere's cube.
    glm::vec3 corners[8];
    if (item.mesh->isSkinned()) {
      for (int i = 0; i < 8; ++i)
        corners[i] = item.center + item.radius * glm::vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f);
    } else {
      const glm::vec3 low = item.mesh->getBoundsMin(), high = item.mesh->getBoundsMax();
      for (int i = 0; i < 8; ++i)
        corners[i] = glm::vec3(item.matrix * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y,
                                                       i & 4 ? high.z : low.z, 1.0f));
    }
    ++m_occlusionStats.tested;
    if (m_occlusionBuffer.isBoxOccluded(corners)) {
      m_occluded[static_cast<size_t>(item.entity)] = 1;
      ++m_occlusionStats.culled;
    }
  }
  m_occlusionStats.coverage = m_occlusionBuffer.coverage();
  m_occlusionStats.milliseconds =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  uploadDebugTexture();
}

void RenderSystem::shutdownOcclusion() {
  if (m_occlusionDebugTexture)
    glDeleteTextures(1, &m_occlusionDebugTexture);
  m_occlusionDebugTexture = 0;
}
