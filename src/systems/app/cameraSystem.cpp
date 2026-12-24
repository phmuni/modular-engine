
// Camera system implementation for handling camera movement, orientation, and view/projection matrix calculations.

#include "systems/app/cameraSystem.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/rigidBody.h"
#include "components/tags.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "systems/app/windowSystem.h"
#include "systems/physics/physicsSystem.h"
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/constants.hpp>

void CameraSystem::update(float deltaTime, SystemManager &systemManager) {

  m_navigating = false;
  if (!viewCamera())
    return;
  auto &state = systemManager.getSystem<StateSystem>();
  auto &windowSystem = systemManager.getSystem<WindowSystem>();

  const bool cursorLocked = state.isToggled(Toggle::CursorLock);
  const bool flying = m_input.isEditorFlying(); // the right button: the mouse is the camera's while it is down
  windowSystem.setCursor(cursorLocked || flying);

  m_navigating = canNavigate(state) && (cursorLocked || flying);
  followLens();
  if (m_navigating) {
    Camera &cam = *movableView();
    updateOrientation(cam);
    if (flying)
      updateEditorFlight(cam, deltaTime, state);
    else
      updatePositionFromInput(cam, deltaTime, state);
    m_editorOverridesRig = m_editorOverridesRig || (m_editing && m_editorShown);
    updateFrontVector(cam);
  }
  if (Camera *active = m_componentManager.tryGet<Camera>(getActiveCamera()))
    updateFrontVector(*active);
}

const Camera *CameraSystem::viewCamera() const {
  if (const Camera *own = ownView())
    return own;
  return m_activeCamera != -1 ? m_componentManager.tryGet<Camera>(m_activeCamera) : nullptr;
}

namespace {
// A camera placed relative to its Transform, as one in the world
Camera inTheWorld(Camera camera, const Transform *transform) {
  if (camera.isRelative && transform)
    camera.position += transform->position;
  camera.isRelative = false;
  return camera;
}
} // namespace

Camera *CameraSystem::movableView() {
  if (!m_editing || !m_editorShown)
    return m_activeCamera != -1 ? m_componentManager.tryGet<Camera>(m_activeCamera) : nullptr;
  if (!m_ownView) {
    const Camera *seen = viewCamera();
    if (!seen)
      return nullptr;
    m_ownView = inTheWorld(*seen, m_componentManager.tryGet<Transform>(m_activeCamera));
    followLens();
  }
  return &*m_ownView;
}

void CameraSystem::followLens() {
  if (!m_ownView)
    return;
  const Camera *active = m_activeCamera != -1 ? m_componentManager.tryGet<Camera>(m_activeCamera) : nullptr;
  Camera &own = *m_ownView;
  const Camera &from = active ? *active : own;
  own.moveSpeed = viewSettings.speed > 0.0f ? viewSettings.speed : from.moveSpeed;
  own.mouseSensitivity = viewSettings.sensitivity > 0.0f ? viewSettings.sensitivity : from.mouseSensitivity;
  own.fov = viewSettings.fov > 0.0f ? viewSettings.fov : from.fov;
  own.smoothFactor = from.smoothFactor;
  own.aspectRatio = from.aspectRatio;
  own.viewDistance = from.viewDistance;
  own.shadowDistance = from.shadowDistance;
}

void CameraSystem::lookThrough(Entity camera) {
  const Camera *through = m_componentManager.tryGet<Camera>(camera);
  if (!through)
    return;
  if (camera == m_activeCamera) {
    m_ownView.reset();
    m_editorOverridesRig = false; // its rig places it again, as in the game
  } else {
    m_ownView = inTheWorld(*through, m_componentManager.tryGet<Transform>(camera));
    followLens();
  }
}

void CameraSystem::alignWithView(Entity camera) {
  const Camera *seen = viewCamera();
  Camera *placed = m_componentManager.tryGet<Camera>(camera);
  if (!seen || !placed || seen == placed)
    return;
  const Camera view = inTheWorld(*seen, m_componentManager.tryGet<Transform>(m_activeCamera));
  placed->position = view.position;
  if (const Transform *transform = placed->isRelative ? m_componentManager.tryGet<Transform>(camera) : nullptr)
    placed->position -= transform->position;
  placed->yaw = view.yaw;
  placed->pitch = view.pitch;
  placed->front = view.front;
  placed->up = view.up;
  if (camera == m_activeCamera)
    m_editorOverridesRig = true; // else its rig would put it back in the next frame
}

void CameraSystem::setEditorNavigation(bool editing, bool editorShown) {
  m_editing = editing;
  m_editorShown = editorShown;
  if (!editing) {
    m_editorOverridesRig = false;
    m_ownView.reset(); // the game's camera is what is seen; paused, the view starts from there (see EngineEditing)
  }
}

bool CameraSystem::canNavigate(const StateSystem &state) const {
  return (m_editing && m_editorShown) || state.isToggled(Toggle::FreeCamera);
}

namespace {
// CameraRig::avoidWalls
constexpr float kWallPivot = 0.6f;    // the wall is looked for from this far above the target's position
constexpr float kWallMargin = 0.25f;  // kept from a wall
constexpr float kWallNearest = 0.4f;  // it never comes closer to the target than this
constexpr float kWallRelease = 0.25f; // seconds to go back once it is clear
} // namespace

bool CameraSystem::resolveRigTarget(CameraRig &rig, float deltaTime) {
  if (rig.targetEntity != -1 && rig.resolvedName == rig.target && m_componentManager.has<Transform>(rig.targetEntity))
    return true;
  if (rig.target.empty()) {
    rig.targetEntity = -1;
    return false;
  }
  // Gone, or renamed: look again, not every frame while it is missing (a game time of 0 is the editor looking: always)
  if (rig.resolvedName == rig.target && deltaTime > 0.0f && (rig.retryTimer -= deltaTime) > 0.0f)
    return false;
  rig.retryTimer = 0.25f;
  Entity found = -1;
  m_componentManager.forEachComponent<Name>([&](Entity entity, Name &name) {
    if (name.name == rig.target && (found == -1 || entity < found) && m_componentManager.has<Transform>(entity))
      found = entity;
  });
  rig.targetEntity = found;
  rig.resolvedName = rig.target;
  rig.primed = false;
  return found != -1;
}

void CameraSystem::updateRigs(float deltaTime, SystemManager &systemManager) {
  const bool placedByGame = m_manualPlacement;
  m_manualPlacement = false;
  const Entity entity = getActiveCamera();
  if (entity == -1)
    return;
  CameraRig *rig = m_componentManager.tryGet<CameraRig>(entity);
  Camera *cam = m_componentManager.tryGet<Camera>(entity);
  if (!rig || !cam)
    return;
  const auto &state = systemManager.getSystem<StateSystem>();
  if (state.isToggled(Toggle::FreeCamera) || placedByGame || m_editorOverridesRig) {
    rig->primed = false; // whoever moved the camera, the rig starts from where it should be when it takes over again
    return;
  }
  if (!resolveRigTarget(*rig, deltaTime)) {
    if (rig->lockEntity != -1)
      setLock(*rig, -1, true); // nothing followed: nothing to keep a target in view from
    return;
  }
  const Transform &target = m_componentManager.get<Transform>(rig->targetEntity);

  const bool running = deltaTime > 0.0f;
  if (running)
    updateLock(*rig, deltaTime, systemManager); // may let go, or switch on a flick
  // (a target destroyed while the game stood still is let go by the next running update)
  const Transform *lockedOn = rig->lockEntity != -1 ? m_componentManager.tryGet<Transform>(rig->lockEntity) : nullptr;
  const bool locked = lockedOn != nullptr;
  if (rig->orbit && running && !locked) {
    glm::vec2 turn(0.0f); // degrees: x around the target, y up and down
    if (state.isToggled(Toggle::CursorLock) || m_input.isMouseButtonDown(MouseButton::Right))
      turn += m_input.getMouseDelta() * rig->orbitSensitivity;
    turn +=
        glm::vec2(m_input.getGamepadAxis(SDL_GAMEPAD_AXIS_RIGHTX), m_input.getGamepadAxis(SDL_GAMEPAD_AXIS_RIGHTY)) *
        rig->orbitSpeed * deltaTime;
    rig->orbitYaw = std::fmod(rig->orbitYaw - turn.x, 360.0f); // moving right looks right: the camera goes left
    rig->orbitPitch = glm::clamp(rig->orbitPitch + turn.y, -20.0f, 80.0f);
  }

  // How much of the way to where it should be it goes this frame: independent of the frame rate
  auto blend = [&](float seconds) {
    return !running || !rig->primed || seconds <= 0.0f ? 1.0f : 1.0f - std::exp(-deltaTime / seconds);
  };
  const float targetYaw = rig->followRotation ? target.rotation.y : 0.0f;
  float yawStep = std::fmod(targetYaw - rig->yaw, 360.0f); // the short way round
  if (yawStep > 180.0f)
    yawStep -= 360.0f;
  else if (yawStep < -180.0f)
    yawStep += 360.0f;
  rig->yaw = rig->primed ? rig->yaw + yawStep * blend(rig->rotationSmoothing) : targetYaw;

  // Locked on: the orbit turns the camera behind the followed entity, looking toward the target, a little from above
  glm::vec3 lockPoint(0.0f);
  if (locked) {
    lockPoint = lockedOn->position + glm::vec3(0.0f, rig->lockHeight, 0.0f);
    const glm::vec3 toward = lockPoint - target.position;
    if (toward.x * toward.x + toward.z * toward.z > 1e-4f) {
      const float lockYaw = glm::degrees(std::atan2(-toward.x, -toward.z)); // a yaw of 0 looks down -Z
      float step = std::fmod(lockYaw - rig->yaw - rig->orbitYaw, 360.0f);
      if (step > 180.0f)
        step -= 360.0f;
      else if (step < -180.0f)
        step += 360.0f;
      const float turn = blend(std::max(rig->rotationSmoothing, 0.12f));
      rig->orbitYaw += step * turn;
      rig->orbitPitch += (10.0f - rig->orbitPitch) * turn;
    }
  }

  // The offset in the rig's frame (x right, y up, z behind), tilted up by the orbit pitch, then turned by the yaw
  const float yaw = glm::radians(rig->yaw + rig->orbitYaw), pitch = glm::radians(rig->orbitPitch);
  const glm::vec3 tilted(rig->offset.x, rig->offset.y * std::cos(pitch) + rig->offset.z * std::sin(pitch),
                         rig->offset.z * std::cos(pitch) - rig->offset.y * std::sin(pitch));
  const glm::vec3 forward(-std::sin(yaw), 0.0f, -std::cos(yaw)), right(std::cos(yaw), 0.0f, -std::sin(yaw));
  const glm::vec3 wantedPosition =
      target.position + right * tilted.x + glm::vec3(0.0f, tilted.y, 0.0f) - forward * tilted.z;
  // Locked: a point between the two, nearer the followed entity, so both stay in the picture
  const glm::vec3 wantedFocus =
      locked ? glm::mix(target.position, lockPoint, 0.4f) : target.position + forward * rig->lookAhead;

  rig->position = rig->primed ? glm::mix(rig->position, wantedPosition, blend(rig->positionSmoothing)) : wantedPosition;
  rig->focus = rig->primed ? glm::mix(rig->focus, wantedFocus, blend(rig->rotationSmoothing)) : wantedFocus;
  glm::vec3 place = rig->position;
  if (rig->avoidWalls) {
    const glm::vec3 from = target.position + glm::vec3(0.0f, kWallPivot, 0.0f);
    const float clear = clearShare(*rig, from, rig->position, systemManager);
    rig->reach = rig->primed && clear > rig->reach ? glm::mix(rig->reach, clear, blend(kWallRelease)) : clear;
    place = glm::mix(from, rig->position, rig->reach);
  }
  rig->primed = true;

  if (glm::distance(place, rig->focus) > 1e-4f) { // a camera on its target has no direction
    glm::vec3 offset(0.0f); // a camera relative to its own Transform keeps the place it is given relative to that
    if (cam->isRelative)
      if (const Transform *own = m_componentManager.tryGet<Transform>(entity))
        offset = own->position;
    cam->lookAt(place - offset, rig->focus - offset);
  }
}

void CameraSystem::shake(float degrees, float seconds, float frequency) {
  if (!(degrees > 0.0f) || !(seconds > 0.0f) || !std::isfinite(degrees) || !std::isfinite(seconds) ||
      !std::isfinite(frequency))
    return;
  if (m_shakes.size() >= 32) // a script that shakes every frame: the oldest is nearly over
    m_shakes.erase(m_shakes.begin());
  m_shakes.push_back({degrees, seconds, std::max(frequency, 0.1f)});
}

void CameraSystem::stopShakes() {
  m_shakes.clear();
  m_shake = glm::vec3(0.0f);
}

void CameraSystem::updateShakes(float seconds) {
  m_shake = glm::vec3(0.0f);
  if (m_shakes.empty())
    return;
  for (Shake &shake : m_shakes) {
    shake.time += seconds;
    const float left = 1.0f - shake.time / shake.seconds;
    if (left <= 0.0f)
      continue;
    // Three waves out of step with each other, so it neither repeats nor needs a random number (runs stay the same)
    const float phase = shake.time * shake.frequency * glm::pi<float>();
    const glm::vec3 waves(std::cos(phase) * 0.7f + std::sin(phase * 1.7f) * 0.3f, std::sin(phase * 0.9f + 1.0f),
                          std::sin(phase * 1.2f));
    m_shake += waves * glm::vec3(1.0f, 0.8f, 0.5f) * (shake.degrees * left * left);
  }
  m_shakes.erase(std::remove_if(m_shakes.begin(), m_shakes.end(), [](const Shake &s) { return s.time >= s.seconds; }),
                 m_shakes.end());
  if (const float size = glm::length(m_shake); size > kMostShake)
    m_shake *= kMostShake / size;
  m_shake = glm::radians(m_shake);
}

namespace {
glm::mat4 shaken(const glm::mat4 &view, const glm::vec3 &turn) {
  if (turn == glm::vec3(0.0f))
    return view;
  glm::mat4 rotation = glm::rotate(glm::mat4(1.0f), turn.x, glm::vec3(1.0f, 0.0f, 0.0f));
  rotation = glm::rotate(rotation, turn.y, glm::vec3(0.0f, 1.0f, 0.0f));
  return glm::rotate(rotation, turn.z, glm::vec3(0.0f, 0.0f, 1.0f)) * view;
}
} // namespace

glm::mat4 CameraSystem::getViewMatrix(const Camera &cam) const {
  if (m_componentManager.has<Transform>(getActiveCamera()) && cam.isRelative) {
    auto &transform = m_componentManager.get<Transform>(getActiveCamera());
    auto finalPosition = transform.position + cam.position;
    return shaken(glm::lookAt(finalPosition, finalPosition + cam.front, cam.viewUp()), m_shake);
  }

  return shaken(glm::lookAt(cam.position, cam.position + cam.front, cam.viewUp()), m_shake);
}

glm::mat4 CameraSystem::getProjectionMatrix(const Camera &cam) const {
  return glm::perspective(
      glm::radians(cam.fov), m_viewAspect > 0.0f ? m_viewAspect : cam.aspectRatio, EngineConfig::CAMERA_NEAR,
      std::isfinite(cam.viewDistance) ? std::clamp(cam.viewDistance, 1.0f, 20000.0f) : EngineConfig::CAMERA_FAR);
}

void CameraSystem::updateFrontVector(Camera &cam) { cam.updateFront(); }

void CameraSystem::updateOrientation(Camera &cam) {
  float xoffset = m_input.getMouseXOffset() * cam.mouseSensitivity / cam.smoothFactor;
  float yoffset = m_input.getMouseYOffset() * cam.mouseSensitivity / cam.smoothFactor;
  // A still mouse leaves the yaw as it is: -30 written back as 330 is the same view, but a change to the scene
  if (xoffset != 0.0f) {
    cam.yaw += xoffset;
    if (cam.yaw >= 360.0f)
      cam.yaw -= 360.0f;
    else if (cam.yaw < 0.0f)
      cam.yaw += 360.0f;
  }
  cam.pitch -= yoffset;

  cam.pitch = glm::clamp(cam.pitch, -89.9f, 89.9f);
}

namespace {
constexpr float kFastFlight = 4.0f; // how much faster Shift flies the camera
}

bool CameraSystem::flyingFast() const {
  return m_input.isRawKeyDown(SDL_SCANCODE_LSHIFT) || m_input.isRawKeyDown(SDL_SCANCODE_RSHIFT);
}

void CameraSystem::updatePositionFromInput(Camera &cam, float deltaTime, const StateSystem &state) {
  float velocity = cam.moveSpeed * (flyingFast() ? kFastFlight : 1.0f) * deltaTime;
  float angleRad = glm::radians(-cam.yaw);
  float cosA = cos(angleRad);
  float sinA = sin(angleRad);

  if (m_input.isActionPressed(Action::MoveForward)) {
    cam.position.z -= cosA * velocity;
    cam.position.x -= sinA * velocity;
  }
  if (m_input.isActionPressed(Action::MoveBackward)) {
    cam.position.z += cosA * velocity;
    cam.position.x += sinA * velocity;
  }
  if (m_input.isActionPressed(Action::MoveLeft)) {
    cam.position.z += sinA * velocity;
    cam.position.x -= cosA * velocity;
  }
  if (m_input.isActionPressed(Action::MoveRight)) {
    cam.position.z -= sinA * velocity;
    cam.position.x += cosA * velocity;
  }
  if (state.isToggled(Toggle::FreeCameraVertical)) {
    if (m_input.isActionPressed(Action::MoveUp))
      cam.position.y += velocity;
    if (m_input.isActionPressed(Action::MoveDown))
      cam.position.y -= velocity;
  }
}

void CameraSystem::updateEditorFlight(Camera &cam, float deltaTime, const StateSystem &state) {
  const float wheel = m_input.getFlyWheel();
  if (wheel != 0.0f)
    m_flySpeedScale = glm::clamp(m_flySpeedScale * std::pow(1.25f, wheel), 0.05f, 50.0f);

  cam.updateFront();    // the mouse turned it this frame
  cam.up = cam.worldUp; // flying is level, whatever a game's lookAt rolled it to
  const glm::vec3 right = glm::normalize(glm::cross(cam.front, cam.worldUp));
  auto down = [&](SDL_Scancode key) { return m_input.isRawKeyDown(key) ? 1.0f : 0.0f; };
  // Up and down always while editing; in Play the free camera's up/down setting (FreeCameraVertical) decides, as it
  // does with the cursor locked
  const bool free3d = (m_editing && m_editorShown) || state.isToggled(Toggle::FreeCameraVertical);
  const float vertical =
      free3d ? down(SDL_SCANCODE_Q) - std::max(down(SDL_SCANCODE_E), down(SDL_SCANCODE_LCTRL)) : 0.0f;
  // Without up/down, forward stays on the ground plane: looking up and pressing W does not climb
  glm::vec3 forward = cam.front;
  if (!free3d) {
    forward.y = 0.0f;
    forward = glm::dot(forward, forward) > 1e-6f ? glm::normalize(forward) : glm::vec3(0.0f);
  }
  glm::vec3 move = forward * (down(SDL_SCANCODE_W) - down(SDL_SCANCODE_S)) +
                   right * (down(SDL_SCANCODE_D) - down(SDL_SCANCODE_A)) + cam.worldUp * vertical;
  if (glm::dot(move, move) < 1e-6f)
    return;
  cam.position +=
      glm::normalize(move) * (cam.moveSpeed * m_flySpeedScale * (flyingFast() ? kFastFlight : 1.0f) * deltaTime);
}

Entity CameraSystem::getActiveCamera() const { return m_activeCamera; }
void CameraSystem::removeActiveCamera() {
  if (m_activeCamera != -1) {
    m_activeCamera = -1;
    ++m_activeCameraGeneration;
  }
}
void CameraSystem::setActiveCamera(Entity newCamera) {
  if (m_activeCamera != newCamera) {
    m_activeCamera = newCamera;
    ++m_activeCameraGeneration;
  }
}

// Lock-on ------------------------------------------------------------------------------------------------------------

namespace {
Entity rootOf(ComponentManager &components, Entity entity) {
  for (int depth = 0; depth < 64; ++depth) {
    const Parent *parent = components.tryGet<Parent>(entity);
    if (!parent || parent->entity == -1)
      break;
    entity = parent->entity;
  }
  return entity;
}

bool hasTag(ComponentManager &components, Entity entity, const std::string &tag) {
  const Tags *tags = components.tryGet<Tags>(entity);
  return tags && std::find(tags->tags.begin(), tags->tags.end(), tag) != tags->tags.end();
}
} // namespace

CameraRig *CameraSystem::activeRig() const {
  const Entity camera = getActiveCamera();
  return camera == -1 ? nullptr : m_componentManager.tryGet<CameraRig>(camera);
}

bool CameraSystem::inSight(const CameraRig &rig, Entity target, SystemManager &systemManager) const {
  const Transform *follower = m_componentManager.tryGet<Transform>(rig.targetEntity);
  const Transform *aimed = m_componentManager.tryGet<Transform>(target);
  if (!follower || !aimed || !systemManager.hasSystem<PhysicsSystem>())
    return false;
  const glm::vec3 eye = follower->position + glm::vec3(0.0f, 0.6f, 0.0f);
  const glm::vec3 point = aimed->position + glm::vec3(0.0f, rig.lockHeight, 0.0f);
  const glm::vec3 line = point - eye;
  const float distance = glm::length(line);
  if (distance < 1e-3f)
    return true;
  // Walls block the view, the two of them (and what they carry) do not; characters never do
  const Entity ownRoot = rootOf(m_componentManager, rig.targetEntity), targetRoot = rootOf(m_componentManager, target);
  auto other = [&](Entity entity) {
    const Entity root = rootOf(m_componentManager, entity);
    return root != ownRoot && root != targetRoot;
  };
  return !systemManager.getSystem<PhysicsSystem>().raycast(eye, line / distance, distance, other);
}

float CameraSystem::clearShare(const CameraRig &rig, const glm::vec3 &from, const glm::vec3 &to,
                               SystemManager &systemManager) const {
  const float distance = glm::distance(from, to);
  if (distance <= kWallNearest || !systemManager.hasSystem<PhysicsSystem>())
    return 1.0f;
  const Entity ownRoot = rootOf(m_componentManager, rig.targetEntity);
  QueryOptions options;
  options.accept = [&](Entity entity) {
    const RigidBody *body = m_componentManager.tryGet<RigidBody>(entity); // (terrain has none)
    return (!body || (body->type != BodyType::Dynamic && !body->sensor)) &&
           rootOf(m_componentManager, entity) != ownRoot;
  };
  // A sphere and not a ray: the camera sees as much as its near plane is wide, also along a wall
  const PhysicsSystem &physics = systemManager.getSystem<PhysicsSystem>();
  options.layerMask = physics.withoutRagdolls(); // (they say they are their character, which has no RigidBody)
  const std::vector<RayHit> hits = physics.sweepCapsule(from, from, to, to, kWallMargin, options);
  return hits.empty() ? 1.0f : std::max(hits.front().distance, kWallNearest) / distance;
}

Entity CameraSystem::findLockTarget(const CameraRig &rig, int direction, SystemManager &systemManager) const {
  const Camera *cam = m_componentManager.tryGet<Camera>(getActiveCamera());
  const Transform *follower = m_componentManager.tryGet<Transform>(rig.targetEntity);
  if (!cam || !follower || rig.lockTag.empty())
    return -1;
  const glm::mat4 viewProjection = getProjectionMatrix(*cam) * getViewMatrix(*cam);
  // Where an entity's lock point is across the screen (-1 left edge, 1 right edge); nothing behind the camera
  auto screenX = [&](const Transform &transform, float &x) {
    const glm::vec4 clip = viewProjection * glm::vec4(transform.position + glm::vec3(0.0f, rig.lockHeight, 0.0f), 1.0f);
    if (clip.w <= 1e-4f)
      return false;
    x = clip.x / clip.w;
    return true;
  };
  float currentX = 0.0f;
  if (direction != 0) {
    const Transform *current = rig.lockEntity != -1 ? m_componentManager.tryGet<Transform>(rig.lockEntity) : nullptr;
    if (!current || !screenX(*current, currentX))
      return -1;
  }
  const Entity ownRoot = rootOf(m_componentManager, rig.targetEntity);
  Entity best = -1;
  float bestScore = 0.0f;
  m_componentManager.forEachComponent<Tags>([&](Entity entity, Tags &) {
    if (entity == rig.lockEntity || rootOf(m_componentManager, entity) == ownRoot ||
        !hasTag(m_componentManager, entity, rig.lockTag))
      return;
    const Transform *transform = m_componentManager.tryGet<Transform>(entity);
    if (!transform)
      return;
    const float distance = glm::distance(transform->position, follower->position);
    float x = 0.0f;
    if (distance > rig.lockRange || !screenX(*transform, x) || std::abs(x) > 1.2f)
      return;
    float score;
    if (direction == 0) {
      score = std::abs(x) + 0.5f * distance / std::max(rig.lockRange, 1e-3f); // the middle first, then the nearest
    } else {
      const float side = (x - currentX) * static_cast<float>(direction);
      if (side <= 0.02f)
        return; // not on that side
      score = side + 0.1f * distance / std::max(rig.lockRange, 1e-3f);
    }
    if ((best == -1 || score < bestScore) && inSight(rig, entity, systemManager)) {
      best = entity;
      bestScore = score;
    }
  });
  return best;
}

void CameraSystem::setLock(CameraRig &rig, Entity target, bool byTag) {
  if (rig.lockEntity == target)
    return;
  rig.lockEntity = target;
  rig.lockFollower = target == -1 ? -1 : rig.targetEntity;
  rig.lockByTag = byTag;
  rig.lockUnseen = 0.0f;
  rig.lockFlick = 0.0f;
  m_lockChanges.emplace_back(rig.targetEntity, target);
}

Entity CameraSystem::lockOn(Entity target, SystemManager &systemManager) {
  CameraRig *rig = activeRig();
  if (!rig || rig->targetEntity == -1 || !m_componentManager.has<Transform>(rig->targetEntity))
    return -1;
  if (target != -1) {
    if (!m_componentManager.has<Transform>(target) ||
        rootOf(m_componentManager, target) == rootOf(m_componentManager, rig->targetEntity))
      return -1;
    setLock(*rig, target, false);
    return target;
  }
  const Entity found = findLockTarget(*rig, 0, systemManager);
  if (found != -1)
    setLock(*rig, found, true);
  return found;
}

void CameraSystem::unlock() {
  if (CameraRig *rig = activeRig(); rig && rig->lockEntity != -1)
    setLock(*rig, -1, true);
}

Entity CameraSystem::lockTarget() const {
  const CameraRig *rig = activeRig();
  return rig ? rig->lockEntity : -1;
}

bool CameraSystem::switchLockTarget(int direction, SystemManager &systemManager) {
  CameraRig *rig = activeRig();
  if (!rig || rig->lockEntity == -1 || direction == 0)
    return false;
  const Entity next = findLockTarget(*rig, direction < 0 ? -1 : 1, systemManager);
  if (next == -1)
    return false;
  setLock(*rig, next, true);
  return true;
}

void CameraSystem::updateLock(CameraRig &rig, float deltaTime, SystemManager &systemManager) {
  if (rig.lockEntity == -1)
    return;
  const Transform *target = m_componentManager.tryGet<Transform>(rig.lockEntity);
  const Transform *follower = m_componentManager.tryGet<Transform>(rig.targetEntity);
  // Let go: the target is gone, no longer a target, too far, or out of sight too long
  bool keep = target && follower && rig.lockFollower == rig.targetEntity &&
              (!rig.lockByTag || hasTag(m_componentManager, rig.lockEntity, rig.lockTag)) &&
              glm::distance(target->position, follower->position) <= rig.lockBreakRange;
  if (keep) {
    rig.lockUnseen = inSight(rig, rig.lockEntity, systemManager) ? 0.0f : rig.lockUnseen + deltaTime;
    keep = rig.lockUnseen <= rig.lockLostSight;
  }
  if (!keep) {
    setLock(rig, -1, true);
    return;
  }
  // Switching: a quick push of the mouse sideways (it fades in about a tenth of a second) or of the right stick
  int direction = 0;
  rig.lockFlick *= std::exp(-deltaTime / 0.1f);
  rig.lockCooldown = std::max(0.0f, rig.lockCooldown - deltaTime);
  const auto &state = systemManager.getSystem<StateSystem>();
  if (rig.orbit && (state.isToggled(Toggle::CursorLock) || m_input.isMouseButtonDown(MouseButton::Right))) {
    rig.lockFlick += m_input.getMouseDelta().x;
    if (rig.lockCooldown > 0.0f)
      rig.lockFlick = 0.0f; // the rest of the flick that switched
    else if (std::abs(rig.lockFlick) > 60.0f)
      direction = rig.lockFlick > 0.0f ? 1 : -1;
  }
  const float stick = m_input.getGamepadAxis(SDL_GAMEPAD_AXIS_RIGHTX);
  if (std::abs(stick) < 0.3f)
    rig.lockStickArmed = true;
  else if (rig.lockStickArmed && std::abs(stick) > 0.7f) {
    direction = stick > 0.0f ? 1 : -1;
    rig.lockStickArmed = false;
  }
  if (direction != 0) {
    rig.lockFlick = 0.0f;
    rig.lockCooldown = 0.3f;
    const Entity next = findLockTarget(rig, direction, systemManager);
    if (next != -1)
      setLock(rig, next, true);
  }
}
