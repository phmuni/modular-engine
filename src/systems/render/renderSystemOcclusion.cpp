// RenderSystem's occlusion culling: which models hide others this frame, and which are hidden (see setOcclusionCulling
// and OcclusionBuffer).

#include "components/characterController.h"
#include "components/navAgent.h"
#include "components/rigidBody.h"
#include "foundation/config.h"
#include "foundation/sortKey.h"
#include "rendering/fullscreen.h"
#include "rendering/resources/material.h"
#include "systems/render/renderHelpers.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include <chrono>

namespace {
// One model drawn this frame, with what the occlusion test needs
struct OcclusionItem {
  const SceneModel *placed;
  float distance; // from the camera, along the view
  bool occluder;
  bool occludable;
};
} // namespace

void RenderSystem::updateOcclusion(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                   TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                                   const Frustum &frustum) {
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
  for (const SceneModel &placed : m_models) {
    const Model &model = *placed.model;
    const Mesh &mesh = *placed.mesh;
    if (!mesh.isLoaded() || !frustum.intersectsSphere(placed.center, placed.radius))
      continue; // frustum culling's: nothing to hide, and too far to the side to cover anything

    // A part with a custom shader may move its vertices or cut holes: it neither hides nor is hidden
    bool custom = false, opaque = model.opacity >= 1.0f;
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resourceSystem.getMaterial(handle);
      custom = custom || material.getSurface() != 0;
      opaque = opaque && material.getAlphaMode() == AlphaMode::Opaque;
    }
    const float distance = -(view * glm::vec4(placed.center, 1.0f)).z;

    bool occluder = false;
    const bool drawable =
        opaque && !custom && !mesh.isSkinned() && !model.hasHiddenParts() && !mesh.getCollisionIndices().empty();
    if (drawable && model.occluder != OccluderMode::Never && model.farState == FarState::None) {
      if (model.occluder == OccluderMode::Always) {
        occluder = true;
      } else {
        bool still = true;
        for (Entity at = placed.entity; at != -1 && still; at = transformSystem.getParent(componentManager, at)) {
          if (const RigidBody *body = componentManager.tryGet<RigidBody>(at); body && body->type != BodyType::Static)
            still = false;
          if (componentManager.has<CharacterController>(at) || componentManager.has<NavAgent>(at))
            still = false;
        }
        const bool tooMany = mesh.getCollisionIndices().size() / 3 > static_cast<size_t>(kMaxAutoOccluderTriangles);
        // Big on screen, or so near that the camera is in (or next to) its bounds
        const bool big =
            distance <= placed.radius || placed.radius / distance * halfHeightScale >= kMinOccluderScreenSize;
        occluder = still && !tooMany && big;
      }
    }
    const bool occludable = model.occludable && !custom;
    if (!occluder && !occludable)
      continue;
    items.push_back({&placed, distance, occluder, occludable});
    highest = std::max(highest, placed.entity);
  }

  auto uploadDebugTexture = [&] {
    if (!m_occlusionDebugView)
      return;
    m_occlusionBuffer.debugImage(m_occlusionImage);
    const glm::ivec2 size = occlusionDebugSize();
    if (!m_occlusionDebugTexture || sizeOf(m_occlusionDebugTexture) != size) {
      gpu::TextureDesc desc;
      desc.name = "occlusion buffer";
      desc.width = size.x;
      desc.height = size.y;
      desc.sampling.filter = gpu::Filter::Nearest;
      desc.sampling.wrap = gpu::Wrap::Clamp;
      m_occlusionDebugTexture = gpu::createTexture(desc);
    }
    gpu::upload(m_occlusionDebugTexture, m_occlusionImage.data(), m_occlusionImage.size());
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
    const int triangles = static_cast<int>(item->placed->mesh->getCollisionIndices().size() / 3);
    if (triangles > budget)
      continue;
    budget -= triangles;
    const int drawn = m_occlusionBuffer.addTriangles(item->placed->matrix, item->placed->mesh->getCollisionVertices(),
                                                     item->placed->mesh->getCollisionIndices());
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
    const SceneModel &placed = *item.placed;
    glm::vec3 corners[8];
    if (placed.mesh->isSkinned()) {
      for (int i = 0; i < 8; ++i)
        corners[i] =
            placed.center + placed.radius * glm::vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f);
    } else {
      const glm::vec3 low = placed.mesh->getBoundsMin(), high = placed.mesh->getBoundsMax();
      for (int i = 0; i < 8; ++i)
        corners[i] = glm::vec3(placed.matrix *
                               glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1.0f));
    }
    ++m_occlusionStats.tested;
    if (m_occlusionBuffer.isBoxOccluded(corners)) {
      m_occluded[static_cast<size_t>(placed.entity)] = 1;
      ++m_occlusionStats.culled;
    }
  }
  m_occlusionStats.coverage = m_occlusionBuffer.coverage();
  m_occlusionStats.milliseconds =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  uploadDebugTexture();
}
