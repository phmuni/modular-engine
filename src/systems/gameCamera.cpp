// The game API for the active camera: see gameCamera.h.

#include "systems/gameCamera.h"

#include "components/camera.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "systems/cameraSystem.h"

void GameCamera::lookAt(const glm::vec3 &from, const glm::vec3 &target, std::optional<glm::vec3> up) {
  if (m_engine.getState(Toggle::FreeCamera))
    return;
  if (Camera *active = m_engine.getActiveCamera()) {
    glm::vec3 upDirection = active->worldUp;
    if (up) {
      // Whatever is along the view is no use as an up: keep the part across it, or the world's when nothing is left
      const glm::vec3 view = glm::normalize(target - from);
      const glm::vec3 across = *up - view * glm::dot(*up, view);
      if (glm::length(across) > 1e-4f)
        upDirection = glm::normalize(across);
    }
    active->lookAt(from, target, upDirection);
    m_engine.getSystemManager().getSystem<CameraSystem>().noteManualPlacement();
  }
}

void GameCamera::follow(const GameEntity &target, const CameraRig &options) {
  const Entity camera = m_engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  if (camera == -1 || !m_engine.has<Camera>(camera)) {
    LOG_W("[Camera] follow: there is no active camera (a scene without a camera has none to follow with)");
    return;
  }
  if (!target.valid()) {
    LOG_W("[Camera] follow: the target does not exist");
    return;
  }
  CameraRig rig = options;
  rig.target = target.name();
  rig.targetEntity = target.id();
  rig.resolvedName = rig.target;
  rig.primed = false;
  rig.orbitYaw = rig.orbitPitch = 0.0f;
  m_followRequest = rig; // for the next scene load
  // The same target again, with other options: an orbiting camera keeps where the player turned it, and glides there
  const CameraRig *before = m_engine.getComponentManager().tryGet<CameraRig>(camera);
  if (before && before->orbit && rig.orbit && before->targetEntity == rig.targetEntity) {
    rig.primed = before->primed;
    rig.yaw = before->yaw;
    rig.orbitYaw = before->orbitYaw;
    rig.orbitPitch = before->orbitPitch;
    rig.focus = before->focus;
    rig.position = before->position;
    rig.reach = before->reach;
  }
  m_engine.getComponentManager().addInPlace<CameraRig>(camera) = rig;
}

void GameCamera::applyRememberedFollow() {
  if (!m_followRequest)
    return;
  const Entity camera = m_engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  if (camera == -1 || !m_engine.has<Camera>(camera) || m_engine.has<CameraRig>(camera))
    return;
  CameraRig rig = *m_followRequest;
  rig.targetEntity = -1; // entity numbers of the old scene mean nothing: CameraSystem looks the name up again
  rig.primed = false;
  rig.orbitYaw = rig.orbitPitch = 0.0f;
  m_engine.getComponentManager().addInPlace<CameraRig>(camera) = rig;
}

void GameCamera::stopFollow() {
  m_followRequest.reset();
  const Entity camera = m_engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  if (camera != -1)
    m_engine.removeComponent<CameraRig>(camera);
}

bool GameCamera::isFollowing() const {
  const Entity camera = m_engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
  return camera != -1 && m_engine.has<CameraRig>(camera);
}

glm::vec3 GameCamera::position() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? active->position : glm::vec3(0.0f);
}

glm::vec3 GameCamera::forward() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? active->front : glm::vec3(0.0f, 0.0f, -1.0f);
}

glm::vec3 GameCamera::up() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? glm::normalize(active->up) : glm::vec3(0.0f, 1.0f, 0.0f);
}

void GameCamera::shake(float degrees, float seconds, float frequency) {
  m_engine.getSystemManager().getSystem<CameraSystem>().shake(degrees, seconds, frequency);
}

void GameCamera::stopShake() { m_engine.getSystemManager().getSystem<CameraSystem>().stopShakes(); }

float GameCamera::fov() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? active->fov : 90.0f;
}

void GameCamera::setFov(float degrees) {
  if (Camera *active = m_engine.getActiveCamera(); active && degrees > 1.0f && degrees < 179.0f)
    active->fov = degrees;
}

float GameCamera::viewDistance() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? active->viewDistance : 100.0f;
}

void GameCamera::setViewDistance(float distance) {
  if (Camera *active = m_engine.getActiveCamera(); active && distance >= 1.0f && distance <= 20000.0f)
    active->viewDistance = distance;
}

float GameCamera::shadowDistance() const {
  const Camera *active = m_engine.getActiveCamera();
  return active ? active->shadowDistance : 80.0f;
}

void GameCamera::setShadowDistance(float distance) {
  if (Camera *active = m_engine.getActiveCamera(); active && distance >= 1.0f && distance <= 2000.0f)
    active->shadowDistance = distance;
}

GameEntity GameCamera::lockOn() {
  const Entity target = m_engine.getSystemManager().getSystem<CameraSystem>().lockOn(-1, m_engine.getSystemManager());
  return target == -1 ? GameEntity() : m_engine.entity(target);
}

GameEntity GameCamera::lockOn(const GameEntity &target) {
  if (!target.valid())
    return lockOn();
  const Entity locked =
      m_engine.getSystemManager().getSystem<CameraSystem>().lockOn(target.id(), m_engine.getSystemManager());
  if (locked == -1)
    LOG_W("[Camera] lockOn: no camera following an entity, or the target is that entity");
  return locked == -1 ? GameEntity() : m_engine.entity(locked);
}

void GameCamera::unlock() { m_engine.getSystemManager().getSystem<CameraSystem>().unlock(); }

GameEntity GameCamera::lockTarget() const {
  const Entity target = m_engine.getSystemManager().getSystem<CameraSystem>().lockTarget();
  return target == -1 ? GameEntity() : m_engine.entity(target);
}

bool GameCamera::isLocked() const { return m_engine.getSystemManager().getSystem<CameraSystem>().lockTarget() != -1; }

bool GameCamera::switchLockTarget(int direction) {
  return m_engine.getSystemManager().getSystem<CameraSystem>().switchLockTarget(direction, m_engine.getSystemManager());
}
