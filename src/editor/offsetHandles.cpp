#include "editor/offsetHandles.h"

#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/lightPlacement.h"
#include "components/modelMatrix.h"
#include "components/particleEmitter.h"
#include "editor/jointHandles.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace {
glm::mat4 at(const glm::vec3 &position) { return glm::translate(glm::mat4(1.0f), position); }

glm::mat4 along(const glm::vec3 &origin, const glm::vec3 &direction) {
  const float length = glm::length(direction);
  return jointAxisHandle(origin, std::isfinite(length) && length > 1e-6f ? direction / length : glm::vec3(0, 1, 0));
}

bool finite(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
} // namespace

float lightArrowLength(const Light &light) {
  return light.type == LightType::Spot ? std::clamp(light.range * 0.25f, 1.5f, 6.0f) : 3.0f;
}

OffsetHandleOwner offsetHandleOwner(OffsetHandle handle) {
  switch (handle) {
  case OffsetHandle::EmitterOffset:
  case OffsetHandle::EmitterDirection:
  case OffsetHandle::EmitterAttractPoint:
    return OffsetHandleOwner::Emitter;
  case OffsetHandle::HitboxStart:
  case OffsetHandle::HitboxTip:
  case OffsetHandle::HitboxCenter:
    return OffsetHandleOwner::Hitbox;
  case OffsetHandle::HurtboxStart:
  case OffsetHandle::HurtboxTip:
  case OffsetHandle::HurtboxCenter:
    return OffsetHandleOwner::Hurtbox;
  default:
    return OffsetHandleOwner::Light;
  }
}

const char *offsetHandleName(OffsetHandle handle) {
  switch (handle) {
  case OffsetHandle::LightOffset:
  case OffsetHandle::EmitterOffset:
    return "Offset";
  case OffsetHandle::LightDirection:
  case OffsetHandle::EmitterDirection:
    return "Direction";
  case OffsetHandle::EmitterAttractPoint:
    return "Attract point";
  case OffsetHandle::HitboxStart:
  case OffsetHandle::HurtboxStart:
    return "Start";
  case OffsetHandle::HitboxTip:
  case OffsetHandle::HurtboxTip:
    return "Tip";
  case OffsetHandle::HitboxCenter:
  case OffsetHandle::HurtboxCenter:
    return "Center";
  default:
    return "";
  }
}

bool offsetHandleTurns(OffsetHandle handle) {
  return handle == OffsetHandle::LightDirection || handle == OffsetHandle::EmitterDirection;
}

std::vector<OffsetHandle> offsetHandlesOf(ComponentManager &components, Entity entity, OffsetHandleOwner owner) {
  if (entity == -1 || !components.has<Transform>(entity))
    return {};
  if (owner == OffsetHandleOwner::Light) {
    const Light *light = components.tryGet<Light>(entity);
    if (!light)
      return {};
    if (light->type == LightType::Directional)
      return {OffsetHandle::LightDirection};
    if (light->type == LightType::Point)
      return {OffsetHandle::LightOffset};
    return {OffsetHandle::LightOffset, OffsetHandle::LightDirection};
  }
  if (owner == OffsetHandleOwner::Hitbox)
    return components.has<Hitbox>(entity)
               ? std::vector{OffsetHandle::HitboxStart, OffsetHandle::HitboxTip, OffsetHandle::HitboxCenter}
               : std::vector<OffsetHandle>{};
  if (owner == OffsetHandleOwner::Hurtbox)
    return components.has<Hurtboxes>(entity)
               ? std::vector{OffsetHandle::HurtboxStart, OffsetHandle::HurtboxTip, OffsetHandle::HurtboxCenter}
               : std::vector<OffsetHandle>{};
  const ParticleEmitter *emitter = components.tryGet<ParticleEmitter>(entity);
  if (!emitter)
    return {};
  std::vector<OffsetHandle> handles{OffsetHandle::EmitterOffset};
  if (emitter->emissionShape == EmissionShape::Cone || emitter->emissionShape == EmissionShape::Box)
    handles.push_back(OffsetHandle::EmitterDirection);
  if (emitter->attractMode || emitter->distBasedColor) // the color goes by the distance to it
    handles.push_back(OffsetHandle::EmitterAttractPoint);
  return handles;
}

std::optional<glm::mat4> offsetHandleMatrix(ComponentManager &components, Entity entity, OffsetHandle handle) {
  if (handle == OffsetHandle::None || offsetHandleOwner(handle) == OffsetHandleOwner::Hurtbox)
    return std::nullopt;
  const std::vector<OffsetHandle> handles = offsetHandlesOf(components, entity, offsetHandleOwner(handle));
  if (std::find(handles.begin(), handles.end(), handle) == handles.end())
    return std::nullopt;
  const Transform &transform = components.get<Transform>(entity);
  switch (offsetHandleOwner(handle)) {
  case OffsetHandleOwner::Light: {
    const Light &light = components.get<Light>(entity);
    const glm::vec3 origin = lightWorldPosition(light, &transform);
    glm::mat4 own(jointRotation(modelMatrixOf(transform)));
    own[3] = glm::vec4(origin, 1.0f);
    return handle == OffsetHandle::LightOffset ? own : along(origin, lightWorldDirection(light, &transform));
  }
  case OffsetHandleOwner::Emitter: {
    // The simulation neither turns nor scales them with the entity (see ParticleSystem)
    const ParticleEmitter &emitter = components.get<ParticleEmitter>(entity);
    if (handle == OffsetHandle::EmitterOffset)
      return at(transform.position + emitter.offset);
    if (handle == OffsetHandle::EmitterDirection)
      return along(transform.position + emitter.offset, emitter.emitDirection);
    return at(emitter.attractPoint + (emitter.attractPointRelative ? transform.position : glm::vec3(0.0f)));
  }
  default: {
    const Hitbox &hitbox = components.get<Hitbox>(entity);
    const glm::mat4 model = modelMatrixOf(transform);
    const glm::vec3 start(model * glm::vec4(hitbox.start, 1.0f)), tip(model * glm::vec4(hitbox.tip, 1.0f));
    return along(handle == OffsetHandle::HitboxStart ? start
                 : handle == OffsetHandle::HitboxTip ? tip
                                                     : (start + tip) * 0.5f,
                 tip - start);
  }
  }
}

bool setOffsetHandle(ComponentManager &components, Entity entity, OffsetHandle handle, const glm::mat4 &matrix) {
  if (!offsetHandleMatrix(components, entity, handle))
    return false;
  const Transform &transform = components.get<Transform>(entity);
  const glm::vec3 point(matrix[3]);
  const glm::vec3 direction = glm::normalize(glm::vec3(matrix[1]));
  glm::vec3 value(0.0f);
  switch (handle) {
  case OffsetHandle::LightOffset:
    value = lightLocalPosition(point, transform);
    break;
  case OffsetHandle::LightDirection:
    value = lightLocalDirection(direction, transform);
    break;
  case OffsetHandle::EmitterOffset:
    value = point - transform.position;
    break;
  case OffsetHandle::EmitterDirection:
    value = direction;
    break;
  case OffsetHandle::EmitterAttractPoint:
    value = components.get<ParticleEmitter>(entity).attractPointRelative ? point - transform.position : point;
    break;
  default:
    value = jointLocalPoint(modelMatrixOf(transform), point);
  }
  if (!finite(value))
    return false;
  switch (handle) {
  case OffsetHandle::LightOffset:
    components.get<Light>(entity).position = value;
    break;
  case OffsetHandle::LightDirection:
    components.get<Light>(entity).direction = value;
    break;
  case OffsetHandle::EmitterOffset:
    components.get<ParticleEmitter>(entity).offset = value;
    break;
  case OffsetHandle::EmitterDirection:
    components.get<ParticleEmitter>(entity).emitDirection = value;
    break;
  case OffsetHandle::EmitterAttractPoint:
    components.get<ParticleEmitter>(entity).attractPoint = value;
    break;
  default: {
    Hitbox &hitbox = components.get<Hitbox>(entity);
    if (handle == OffsetHandle::HitboxCenter) {
      const glm::vec3 moved = value - (hitbox.start + hitbox.tip) * 0.5f;
      hitbox.start += moved;
      hitbox.tip += moved;
    } else {
      (handle == OffsetHandle::HitboxStart ? hitbox.start : hitbox.tip) = value;
    }
    hitbox.hasPrevious = false; // the next sweep starts from the new blade, not from the old one to it
  }
  }
  return true;
}
