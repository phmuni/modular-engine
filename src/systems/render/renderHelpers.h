#pragma once
// What the files of the render system share: which draws a model has, and what a view sees.

#include "components/hidden.h"
#include "components/model.h"
#include "components/transform.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/mesh.h"
#include <cstdint>
#include <glm/glm.hpp>

// Calls fn(indexStart, indexCount, materialHandle) for each run of parts that are contiguous in the index buffer and
// currently use the same material, among the parts whose material handle passes `include`. Parts sharing a material
// are laid out together, so this is usually one draw per material; a part given a material of its own just becomes
// its own run. With `singlePartIncluded`, a single-part mesh skips `include` (it saves a material lookup per entity
// when the caller knows the answer). The ranges are those of the level of detail `level`, whose parts are laid out in
// the same order as the original's.
template <typename Include, typename Fn>
void forEachDrawRange(const Mesh &mesh, const Model &model, int level, bool singlePartIncluded, Include &&include,
                      Fn &&fn) {
  const auto &submeshes = mesh.getSubmeshes();
  auto materialOf = [&](uint32_t part) {
    return part < model.materialHandles.size() ? model.materialHandles[part] : 0;
  };

  if (submeshes.size() == 1) {
    const IndexRange range = mesh.partRange(0, level);
    if (model.isPartVisible(0) && (singlePartIncluded || include(materialOf(0))) && range.count > 0)
      fn(range.start, range.count, materialOf(0));
    return;
  }

  bool open = false;
  uint32_t start = 0, end = 0, material = 0;

  for (uint32_t index : mesh.getDrawOrder()) {
    const IndexRange part = mesh.partRange(index, level);
    if (part.count == 0)
      continue; // nothing left of it at this level; its neighbors stay contiguous
    const uint32_t partMaterial = materialOf(index);
    if (!model.isPartVisible(index) || !include(partMaterial)) {
      if (open)
        fn(start, end - start, material);
      open = false;
      continue;
    }

    if (open && part.start == end && partMaterial == material) {
      end += part.count;
      continue;
    }
    if (open)
      fn(start, end - start, material);
    open = true;
    start = part.start;
    end = part.start + part.count;
    material = partMaterial;
  }
  if (open)
    fn(start, end - start, material);
}

// Entities without a Transform or marked Hidden are never drawn.
inline bool isHidden(ComponentManager &componentManager, Entity entity) {
  return componentManager.has<Hidden>(entity) || !componentManager.has<Transform>(entity);
}

// Frustum planes (ax + by + cz + d >= 0 inside), extracted from a view-projection matrix whose depth goes from 0 to 1
struct Frustum {
  glm::vec4 planes[6 + 9];
  int count = 6;

  explicit Frustum(const glm::mat4 &viewProjection) {
    const glm::mat4 m = glm::transpose(viewProjection);
    planes[0] = m[3] + m[0];
    planes[1] = m[3] - m[0];
    planes[2] = m[3] + m[1];
    planes[3] = m[3] - m[1];
    planes[4] = m[2];
    planes[5] = m[3] - m[2];
    for (int i = 0; i < count; ++i)
      planes[i] /= glm::length(glm::vec3(planes[i]));
  }

  // Leaves out what cannot cast a shadow, with light that goes toward `light`, inside the hull of `corners`: what
  // stands past all of it, or beside it as the light sees them. `margin` is how far around the hull still counts.
  void keepCastersInto(const glm::vec3 (&corners)[8], const glm::vec3 &light, float margin);

  bool intersectsSphere(const glm::vec3 &center, float radius) const { return intersectsSphere(center, radius, count); }
  // Against the first `planeCount` planes only
  bool intersectsSphere(const glm::vec3 &center, float radius, int planeCount) const {
    for (int i = 0; i < planeCount; ++i)
      if (glm::dot(glm::vec3(planes[i]), center) + planes[i].w < -radius)
        return false;
    return true;
  }
};

// The largest scale along any axis: rotation keeps a bounding sphere's radius, scale stretches it by this much
inline float maxScaleOf(const glm::mat4 &modelMatrix) {
  return glm::sqrt(glm::max(glm::max(glm::dot(glm::vec3(modelMatrix[0]), glm::vec3(modelMatrix[0])),
                                     glm::dot(glm::vec3(modelMatrix[1]), glm::vec3(modelMatrix[1]))),
                            glm::dot(glm::vec3(modelMatrix[2]), glm::vec3(modelMatrix[2]))));
}

inline glm::mat3 calculateNormalMatrix(const glm::mat4 &modelMatrix) {
  return glm::transpose(glm::inverse(glm::mat3(modelMatrix)));
}

// The faces of a cube map in order (+X, -X, +Y, -Y, +Z, -Z): where each looks and which way is up, as shaders read them
inline const glm::vec3 kCubeFaceDirections[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
inline const glm::vec3 kCubeFaceUps[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

// A model less opaque than this is drawn with the transparent ones, but writes its depth down to the second
inline constexpr float kSoftOpacityEnter = 0.95f;
inline constexpr float kSoftOpacityExit = 0.90f;
