#include "systems/physics/ragdollSystem.h"

#include "components/characterController.h"
#include "components/hurtboxes.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/ragdoll.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "foundation/collisionLayers.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/animation/inverseKinematics.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

namespace {
// The rotation of a matrix with its scale taken out
glm::quat rotationOf(const glm::mat4 &matrix) {
  glm::mat3 basis(matrix);
  for (int c = 0; c < 3; ++c)
    if (glm::length(basis[c]) > 1e-8f)
      basis[c] = glm::normalize(basis[c]);
  return glm::normalize(glm::quat_cast(basis));
}

// The matrix with unit axes: where a node is in model space, without the scale `inverse(model world)` brings
glm::mat4 unscaled(const glm::mat4 &matrix) {
  glm::mat4 result = glm::mat4_cast(rotationOf(matrix));
  result[3] = matrix[3];
  return result;
}

float yawOf(const glm::vec3 &direction) { return std::atan2(direction.x, direction.z); }
} // namespace

Entity RagdollSystem::animatedModelOf(Entity entity) const {
  auto skinned = [&](Entity e) {
    const Model *model = m_components.tryGet<Model>(e);
    return model && m_resources.getMesh(model->meshHandle).getAnimation() != nullptr;
  };
  if (!m_components.has<Transform>(entity))
    return -1;
  if (skinned(entity))
    return entity;
  for (Entity child : m_transforms.getDescendants(m_components, entity))
    if (skinned(child))
      return child;
  return -1;
}

Entity RagdollSystem::characterOf(Entity model) const {
  Entity entity = model;
  for (int hops = 0; entity >= 0 && hops < 64; ++hops) {
    if (m_components.has<CharacterController>(entity))
      return entity;
    const Parent *parent = m_components.tryGet<Parent>(entity);
    entity = parent ? parent->entity : -1;
  }
  return -1;
}

RagdollSystem::Ragdoll *RagdollSystem::find(Entity entity) {
  if (const auto it = m_ragdolls.find(entity); it != m_ragdolls.end())
    return &it->second;
  for (auto &[model, ragdoll] : m_ragdolls)
    if (ragdoll.character == entity)
      return &ragdoll;
  const Entity model = animatedModelOf(entity);
  const auto it = model >= 0 ? m_ragdolls.find(model) : m_ragdolls.end();
  return it != m_ragdolls.end() ? &it->second : nullptr;
}

const RagdollSystem::Ragdoll *RagdollSystem::find(Entity entity) const {
  return const_cast<RagdollSystem *>(this)->find(entity);
}

bool RagdollSystem::isRagdoll(Entity entity) const {
  const Ragdoll *ragdoll = find(entity);
  return ragdoll && ragdoll->physics != 0;
}

const RagdollSettings *RagdollSystem::settingsOf(Entity model) const {
  // The model's own settings first, then its parents' (the character's): the one nearer to the model wins
  Entity entity = model;
  for (int hops = 0; entity >= 0 && hops < 64; ++hops) {
    if (const RagdollSettings *settings = m_components.tryGet<RagdollSettings>(entity))
      return settings;
    const Parent *parent = m_components.tryGet<Parent>(entity);
    entity = parent ? parent->entity : -1;
  }
  return nullptr;
}

std::string RagdollSystem::assetOf(Entity entity) const {
  const Entity model = animatedModelOf(entity);
  const RagdollSettings *settings = model >= 0 ? settingsOf(model) : nullptr;
  return settings ? settings->asset : std::string();
}

float RagdollSystem::massOf(Entity entity) const {
  const Ragdoll *ragdoll = find(entity);
  return ragdoll ? ragdoll->mass : 0.0f;
}

void RagdollSystem::startLimp() {
  std::vector<Entity> starting;
  m_components.forEachComponent<RagdollSettings>([&](Entity entity, RagdollSettings &settings) {
    if (settings.startLimp && !settings.started)
      starting.push_back(entity);
  });
  for (Entity entity : starting) {
    const Entity model = animatedModelOf(entity);
    if (model < 0) { // nothing to make limp, so it is not retried every frame
      LOG_W("[Ragdoll] entity %d has startLimp but no skinned model", entity);
      m_components.get<RagdollSettings>(entity).started = true;
      continue;
    }
    // Retried while the model is not ready (no pose yet); done once the bodies are there
    if (set(entity, true, RagdollOptions()))
      m_components.get<RagdollSettings>(entity).started = true;
  }
}

int RagdollSystem::physicsId(Entity entity) const {
  const Ragdoll *ragdoll = find(entity);
  return ragdoll ? ragdoll->physics : 0;
}

const RagdollDescription *RagdollSystem::description(Entity entity) const {
  const Ragdoll *ragdoll = find(entity);
  return ragdoll ? ragdoll->description.get() : nullptr;
}

std::string RagdollSystem::overridesPath(uint32_t meshHandle, const std::string &asset) const {
  if (!asset.empty())
    return EngineConfig::resolveAsset(asset);
  // assets/ragdolls/<model file name>.json
  const std::string stem = std::filesystem::path(m_resources.getMeshPath(meshHandle)).stem().string();
  return EngineConfig::resolveAsset("ragdolls/" + stem + ".json");
}

std::string RagdollSystem::cacheKey(uint32_t meshHandle, const std::string &asset) const {
  return std::to_string(meshHandle) + "|" + overridesPath(meshHandle, asset);
}

nlohmann::json RagdollSystem::overridesOf(uint32_t meshHandle, const std::string &asset) {
  const std::string key = cacheKey(meshHandle, asset);
  if (const auto it = m_overrides.find(key); it != m_overrides.end())
    return it->second;
  nlohmann::json overrides = nlohmann::json::object();
  const std::string path = overridesPath(meshHandle, asset);
  std::error_code error;
  if (std::filesystem::exists(path, error)) {
    std::ifstream in(path);
    nlohmann::json file = nlohmann::json::parse(in, nullptr, false);
    if (file.is_object())
      overrides = file;
    else
      LOG_E("[Ragdoll] %s is not a JSON object; the skeleton's own settings are used", path.c_str());
  }
  return m_overrides[key] = overrides;
}

void RagdollSystem::setOverrides(uint32_t meshHandle, const nlohmann::json &overrides, const std::string &asset) {
  const std::string key = cacheKey(meshHandle, asset);
  m_overrides[key] = overrides;
  m_descriptions.erase(key);
  m_shapes.erase(key);
  m_refused.erase(key);
}

void RagdollSystem::reloadOverrides(uint32_t meshHandle, const std::string &asset) {
  const std::string key = cacheKey(meshHandle, asset);
  m_overrides.erase(key);
  m_descriptions.erase(key);
  m_shapes.erase(key);
  m_refused.erase(key);
}

bool RagdollSystem::saveOverrides(uint32_t meshHandle, const nlohmann::json &overrides, std::string *error,
                                  const std::string &asset) {
  const std::string path = overridesPath(meshHandle, asset);
  std::error_code fsError;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), fsError);
  std::ofstream out(path);
  if (!out) {
    if (error)
      *error = "cannot write " + path;
    return false;
  }
  out << overrides.dump(2) << "\n";
  return true;
}

std::shared_ptr<const RagdollDescription> RagdollSystem::descriptionOf(uint32_t meshHandle, const std::string &asset) {
  return describe(meshHandle, asset);
}

std::vector<Entity> RagdollSystem::limpModels() const {
  std::vector<Entity> limp;
  for (const auto &[model, ragdoll] : m_ragdolls)
    if (ragdoll.physics != 0)
      limp.push_back(model);
  return limp;
}

bool RagdollSystem::bodyFrames(Entity model, std::vector<glm::mat4> &frames) const {
  const auto it = m_ragdolls.find(model);
  return it != m_ragdolls.end() && it->second.physics != 0 && m_physics.ragdollFrames(it->second.physics, frames);
}

std::shared_ptr<const RagdollDescription> RagdollSystem::describe(uint32_t meshHandle, const std::string &asset) {
  const std::string key = cacheKey(meshHandle, asset);
  if (const auto it = m_descriptions.find(key); it != m_descriptions.end())
    return it->second;
  const Mesh &mesh = m_resources.getMesh(meshHandle);
  if (!mesh.getAnimation()) { // not a skinned model: nothing to build a ragdoll from
    auto none = std::make_shared<RagdollDescription>();
    none->error = "the model has no skeleton";
    return m_descriptions[key] = none;
  }
  const nlohmann::json overrides = overridesOf(meshHandle, asset);
  auto description = std::make_shared<RagdollDescription>(
      describeRagdoll(*mesh.getAnimation(), mesh.getBoundsMin(), mesh.getBoundsMax(), &overrides));
  return m_descriptions[key] = description;
}

bool RagdollSystem::set(Entity entity, bool on, const RagdollOptions &options) {
  const Entity model = animatedModelOf(entity);
  if (model < 0) {
    if (on)
      LOG_W("[Ragdoll] entity %d has no skinned model to make limp", entity);
    return false;
  }
  if (on)
    return turnOn(model, options);
  RagdollOptions getUp = options;
  if (!getUp.blendBack) {
    const RagdollSettings *settings = settingsOf(model);
    getUp.blendBack = settings ? settings->blendBack : 0.0f;
  }
  turnOff(model, getUp);
  return true;
}

bool RagdollSystem::turnOn(Entity model, const RagdollOptions &options) {
  PROFILE_SCOPE("ragdoll on");
  const Model &modelComponent = m_components.get<Model>(model);
  const Mesh &mesh = m_resources.getMesh(modelComponent.meshHandle);
  if (!mesh.getAnimation())
    return false;
  const MeshAnimation &animation = *mesh.getAnimation();
  const Skeleton &skeleton = animation.skeleton;

  if (const auto it = m_ragdolls.find(model); it != m_ragdolls.end()) {
    if (it->second.physics != 0) { // already limp: a new blow only pushes it
      if (options.impulse != glm::vec3(0.0f)) {
        std::vector<glm::mat4> frames;
        m_physics.ragdollFrames(it->second.physics, frames);
        m_physics.ragdollImpulse(it->second.physics, options.impulse,
                                 options.at.value_or(frames.empty() ? glm::vec3(0.0f) : glm::vec3(frames[0][3])));
      }
      return true;
    }
    drop(model, false); // one that was blending back goes limp again from the pose on screen
  }
  // The character's settings pick the file (its own, or one other characters of the model share) and scale the mass
  const RagdollSettings *settings = settingsOf(model);
  // At least 0.01: a scene file can hold anything, and a body without mass is not one Jolt can move
  const float massScale = settings ? std::max(settings->massScale, 0.01f) : 1.0f;
  const std::shared_ptr<const RagdollDescription> description =
      describe(modelComponent.meshHandle, settings ? settings->asset : std::string());
  if (!description->valid()) {
    if (m_refused.insert(cacheKey(modelComponent.meshHandle, settings ? settings->asset : std::string())).second)
      LOG_W("[Ragdoll] %s: %s", m_resources.getMeshPath(modelComponent.meshHandle).c_str(), description->error.c_str());
    return false;
  }

  std::vector<glm::mat4> nodes; // model space, now
  const Transform *placed = m_components.tryGet<Transform>(model);
  if (!placed || !m_animation.currentGlobals(model, nodes) || nodes.size() != skeleton.nodes.size())
    return false;
  const Transform &transform = *placed;
  const glm::mat4 world = TransformSystem::calculateModelMatrix(transform);
  const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);

  // Rest rotations (model space) to work out how far each hinge is bent already
  std::vector<NodePose> restPose = SkeletonPose::rest(skeleton);
  std::vector<glm::mat4> restGlobals, restJoints;
  SkeletonPose::jointMatrices(skeleton, restPose, restGlobals, restJoints);

  std::vector<PhysicsSystem::RagdollBody> bodies;
  const std::vector<RagdollBoneDescription> &bones = description->bones;
  for (size_t i = 0; i < bones.size(); ++i) {
    const RagdollBoneDescription &bone = bones[i];
    const glm::mat4 frame = world * unscaled(nodes[bone.node]);
    PhysicsSystem::RagdollBody body;
    body.position = glm::vec3(frame[3]);
    body.rotation = rotationOf(frame);
    // (Jolt never comes back from the limits of a joint between bodies turned by no number)
    if (!std::isfinite(glm::dot(body.position, body.position) + glm::dot(body.rotation, body.rotation) + scale)) {
      LOG_W("[Ragdoll] entity %d: its place in the world is not made of finite numbers", model);
      return false;
    }
    const float length = bone.length * scale, radius = std::min(bone.radius * scale, length * 0.5f);
    body.radius = radius;
    body.halfHeight = std::max(length * 0.5f - radius, 0.005f);
    body.shapeCenter = bone.offset * scale + bone.direction * (length * 0.5f);
    body.shapeRotation = InverseKinematics::rotationBetween(glm::vec3(0, 1, 0), bone.direction);
    body.mass = bone.mass * massScale;
    body.parent = bone.parent;
    body.pivot = body.position;
    if (bone.joint == RagdollBoneDescription::Joint::Hinge) {
      body.joint = PhysicsSystem::RagdollBody::Joint::Hinge;
      body.axis = body.rotation * bone.hingeAxis;
      // How far it is bent already, from its rest pose, about the hinge: the limits are measured from this pose
      const glm::quat parentCurrent = rotationOf(nodes[bones[bone.parent].node]);
      const glm::quat childCurrent = rotationOf(nodes[bone.node]);
      const glm::quat parentRest = rotationOf(restGlobals[bones[bone.parent].node]);
      const glm::quat childRest = rotationOf(restGlobals[bone.node]);
      const glm::quat bend =
          (glm::inverse(parentCurrent) * childCurrent) * glm::inverse(glm::inverse(parentRest) * childRest);
      const glm::vec3 axisInParent = glm::inverse(parentRest) * (childRest * bone.hingeAxis);
      float angle = glm::degrees(2.0f * std::atan2(glm::dot(glm::vec3(bend.x, bend.y, bend.z), axisInParent), bend.w));
      angle = angle > 180.0f ? angle - 360.0f : (angle < -180.0f ? angle + 360.0f : angle);
      body.twistMin = std::min(0.0f, bone.flexMin - angle);
      body.twistMax = std::max(0.0f, bone.flexMax - angle);
    } else {
      body.joint = PhysicsSystem::RagdollBody::Joint::SwingTwist;
      body.axis = body.rotation * bone.direction;
      body.swingNormal = bone.swingNormal;
      body.swingPlane = bone.swingPlane;
      body.twistMin = bone.twistMin;
      body.twistMax = bone.twistMax;
    }
    bodies.push_back(body);
  }

  Ragdoll ragdoll;
  ragdoll.model = model;
  ragdoll.character = characterOf(model);
  ragdoll.followed = ragdoll.character >= 0 ? ragdoll.character : model;
  ragdoll.mesh = modelComponent.meshHandle;
  ragdoll.description = description;
  for (const PhysicsSystem::RagdollBody &body : bodies)
    ragdoll.mass += body.mass;
  glm::vec3 velocity(0.0f);
  if (ragdoll.character >= 0)
    velocity = m_components.get<CharacterController>(ragdoll.character).velocity;
  const Entity owner = ragdoll.followed;
  ragdoll.physics = m_physics.createRagdoll(owner, bodies, velocity);
  if (ragdoll.physics == 0) {
    LOG_W("[Ragdoll] entity %d: the bodies could not be made", model);
    return false;
  }
  ragdoll.hipsOffset = bodies[0].position - m_components.get<Transform>(ragdoll.followed).position;
  if (ragdoll.character >= 0)
    m_physics.setCharacterEnabled(ragdoll.character, false);
  if (options.impulse != glm::vec3(0.0f)) {
    glm::vec3 point = bodies[0].position;
    for (size_t i = 0; i < bones.size(); ++i)
      if (bones[i].node == detectHumanoid(skeleton).chest)
        point = bodies[i].position + bodies[i].rotation * bones[i].direction * (bones[i].length * scale * 0.5f);
    m_physics.ragdollImpulse(ragdoll.physics, options.impulse, options.at.value_or(point));
  }
  m_ragdolls[model] = std::move(ragdoll);
  return true;
}

void RagdollSystem::drop(Entity model, bool restoreCharacter) {
  const auto it = m_ragdolls.find(model);
  if (it == m_ragdolls.end())
    return;
  if (it->second.physics != 0)
    m_physics.destroyRagdoll(it->second.physics);
  if (restoreCharacter && it->second.character >= 0)
    m_physics.setCharacterEnabled(it->second.character, true);
  m_animation.clearPoseOverride(model);
  m_ragdolls.erase(it);
}

void RagdollSystem::turnOff(Entity model, const RagdollOptions &options) {
  PROFILE_SCOPE("ragdoll off");
  const auto it = m_ragdolls.find(model);
  if (it == m_ragdolls.end() || it->second.physics == 0)
    return;
  Ragdoll &ragdoll = it->second;
  std::vector<glm::mat4> frames;
  if (!m_physics.ragdollFrames(ragdoll.physics, frames) || !m_components.has<Transform>(ragdoll.followed) ||
      !m_components.has<Transform>(model)) { // the bodies are gone already, or who would stand up
    drop(model, true);
    return;
  }
  const Mesh &mesh = m_resources.getMesh(ragdoll.mesh);
  const Skeleton &skeleton = mesh.getAnimation()->skeleton;
  const std::vector<RagdollBoneDescription> &bones = ragdoll.description->bones;
  Transform &followed = m_components.get<Transform>(ragdoll.followed);
  const glm::mat4 world = TransformSystem::calculateModelMatrix(m_components.get<Transform>(model));
  const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);

  // Where the hips ended: the ground there, and the way the body lies, so that the character stands up facing it
  const glm::vec3 hips(frames[0][3]);
  QueryOptions query;
  query.layerMask = CollisionLayers::kAllLayers;
  query.accept = [this,
                  own = ragdoll.followed](Entity entity) { // its own pieces are not the ground: they are still there
    const RigidBody *body = m_components.tryGet<RigidBody>(entity);
    return entity != own && !(body && body->sensor);
  };
  const std::optional<RayHit> ground =
      m_physics.raycast(hips + glm::vec3(0, 0.5f, 0), glm::vec3(0, -1, 0), 4.0f, query);
  const float groundY = ground ? ground->point.y : hips.y - 0.1f * scale;

  // Heading: the hips' front when it is level, else the head's direction (face down) or the feet's (face up)
  std::vector<NodePose> restPose = SkeletonPose::rest(skeleton);
  std::vector<glm::mat4> restGlobals, restJoints;
  SkeletonPose::jointMatrices(skeleton, restPose, restGlobals, restJoints);
  const glm::quat hipsRest = rotationOf(restGlobals[bones[0].node]);
  const glm::quat hipsNow = rotationOf(frames[0]);
  const glm::vec3 front = hipsNow * (glm::inverse(hipsRest) * glm::vec3(0, 0, 1));
  const glm::vec3 headward = hipsNow * (glm::inverse(hipsRest) * glm::vec3(0, 1, 0));
  glm::vec3 heading = glm::vec3(front.x, 0, front.z);
  if (glm::length(heading) < 0.5f)
    heading = front.y < 0.0f ? glm::vec3(headward.x, 0, headward.z) : glm::vec3(-headward.x, 0, -headward.z);
  const glm::vec3 modelFront = glm::mat3(world) * glm::vec3(0, 0, 1);
  if (glm::length(heading) > 1e-3f && glm::length(glm::vec3(modelFront.x, 0, modelFront.z)) > 1e-3f)
    followed.rotation.y += glm::degrees(yawOf(heading) - yawOf(modelFront));
  // Standing: a character's origin is the middle of its capsule; a model alone has its feet at its origin
  float lift = 0.0f;
  if (const CharacterController *controller = m_components.tryGet<CharacterController>(ragdoll.character))
    lift = characterCapsule(*controller, followed.scale).height * 0.5f + 0.05f;
  followed.position = glm::vec3(hips.x, groundY + lift, hips.z);

  // The new model matrix, which is not there until the transforms update: the character's, and the links down to it
  const auto modelMatrix = [&]() {
    const glm::mat4 top = TransformSystem::calculateModelMatrix(followed);
    if (ragdoll.followed == model)
      return top;
    glm::mat4 links(1.0f);
    Entity e = model;
    for (int hops = 0; e >= 0 && e != ragdoll.followed && hops < 64; ++hops) {
      const Parent *parent = m_components.tryGet<Parent>(e);
      if (!parent)
        break;
      links = TransformSystem::calculateModelMatrix(parent->local) * links;
      e = parent->entity;
    }
    return e == ragdoll.followed ? top * links : world;
  };
  glm::mat4 modelNow = modelMatrix();
  if (!ragdoll.description->humanoid) {
    // A person's hips are above its feet; an animal's root may be at one end of it, and that is what stays in place
    const glm::vec3 root(modelNow * glm::vec4(glm::vec3(restGlobals[bones[0].node][3]), 1.0f));
    const glm::vec3 shift(hips.x - root.x, 0.0f, hips.z - root.z);
    const float distance = glm::length(shift);
    // Unless there is a wall in the way, which a character would stand up inside of
    float radius = 0.0f;
    if (const CharacterController *controller = m_components.tryGet<CharacterController>(ragdoll.character))
      radius = characterCapsule(*controller, followed.scale).radius;
    const glm::vec3 from(hips.x, groundY + std::max(lift, 0.1f), hips.z);
    if (distance > 1e-4f && !m_physics.raycast(from, shift / distance, distance + radius, query)) {
      followed.position += shift;
      if (const std::optional<RayHit> there =
              m_physics.raycast(from + shift + glm::vec3(0, 0.5f, 0), glm::vec3(0, -1, 0), 4.0f, query))
        followed.position.y = there->point.y + lift; // on a slope or a step it is not as high
      modelNow = modelMatrix();
    }
  }
  const glm::mat4 modelInverse = glm::inverse(modelNow);

  if (ragdoll.character >= 0)
    m_physics.setCharacterEnabled(ragdoll.character, true);
  const float blendBack = options.blendBack.value_or(0.0f);
  if (blendBack > 0.0f) {
    // The pose on screen as it is now, in the new model frame; the blend leaves it for the animation
    ragdoll.snapshot.assign(skeleton.nodes.size(), glm::mat4(1.0f));
    ragdoll.active.assign(skeleton.nodes.size(), 0);
    for (size_t i = 0; i < bones.size(); ++i) {
      ragdoll.snapshot[bones[i].node] = unscaled(modelInverse * frames[i]);
      ragdoll.active[bones[i].node] = 1;
    }
    ragdoll.blendTime = 0.0f;
    ragdoll.blendDuration = blendBack;
    m_animation.setPoseOverride(model, ragdoll.snapshot, ragdoll.active, 1.0f);
    m_physics.destroyRagdoll(ragdoll.physics);
    ragdoll.physics = 0;
  } else {
    drop(model, false);
  }
}

void RagdollSystem::update(float deltaTime) {
  if (m_ragdolls.empty())
    return;
  PROFILE_SCOPE("ragdoll");
  std::vector<Entity> gone;
  for (auto &[model, ragdoll] : m_ragdolls) {
    const Model *modelComponent = m_components.tryGet<Model>(model);
    if (!modelComponent || modelComponent->meshHandle != ragdoll.mesh ||
        !m_components.has<Transform>(ragdoll.followed)) {
      gone.push_back(model);
      continue;
    }
    if (ragdoll.physics != 0) {
      std::vector<glm::mat4> frames;
      if (!m_physics.ragdollFrames(ragdoll.physics, frames)) { // the physics world was reset under it
        ragdoll.physics = 0;
        gone.push_back(model);
        continue;
      }
      // The character goes where its hips went, so the model, its bounds and its sounds are where the body is
      m_components.get<Transform>(ragdoll.followed).position = glm::vec3(frames[0][3]) - ragdoll.hipsOffset;
    } else if (deltaTime > 0.0f) {
      ragdoll.blendTime += deltaTime;
      if (ragdoll.blendTime >= ragdoll.blendDuration)
        gone.push_back(model);
    }
  }
  for (Entity model : gone) {
    const auto it = m_ragdolls.find(model);
    const bool alive = m_components.tryGet<Model>(model) != nullptr;
    if (it != m_ragdolls.end() && it->second.physics != 0)
      m_physics.destroyRagdoll(it->second.physics);
    if (it != m_ragdolls.end() && it->second.character >= 0 &&
        m_components.has<CharacterController>(it->second.character))
      m_physics.setCharacterEnabled(it->second.character, true);
    (void)alive;
    m_animation.clearPoseOverride(model);
    m_ragdolls.erase(model);
  }
}

void RagdollSystem::pose() {
  if (m_ragdolls.empty())
    return;
  PROFILE_SCOPE("ragdoll pose");
  std::vector<glm::mat4> frames;
  std::vector<glm::mat4> nodes;
  std::vector<uint8_t> active;
  for (auto &[model, ragdoll] : m_ragdolls) {
    const Transform *transform = m_components.tryGet<Transform>(model);
    if (!transform)
      continue;
    if (ragdoll.physics == 0) {
      const float t = glm::clamp(ragdoll.blendTime / std::max(ragdoll.blendDuration, 1e-4f), 0.0f, 1.0f);
      m_animation.setPoseOverride(model, ragdoll.snapshot, ragdoll.active, 1.0f - t * t * (3.0f - 2.0f * t));
      continue;
    }
    if (!m_physics.ragdollFrames(ragdoll.physics, frames))
      continue;
    const Skeleton &skeleton = m_resources.getMesh(ragdoll.mesh).getAnimation()->skeleton;
    const glm::mat4 inverse = glm::inverse(TransformSystem::calculateModelMatrix(*transform));
    nodes.assign(skeleton.nodes.size(), glm::mat4(1.0f));
    active.assign(skeleton.nodes.size(), 0);
    const std::vector<RagdollBoneDescription> &bones = ragdoll.description->bones;
    for (size_t i = 0; i < bones.size() && i < frames.size(); ++i) {
      nodes[bones[i].node] = unscaled(inverse * frames[i]);
      active[bones[i].node] = 1;
    }
    m_animation.setPoseOverride(model, nodes, active, 1.0f);
  }
}

// The animated model whose hurtboxes `entity` stands for: its own, or the one under it whose character it is (not
// one of a character standing on it, a platform's or a room's), or, with no character, the one under a body that has
// the component itself (an animal's RigidBody above its model); -1 for none
Entity RagdollSystem::hurtboxModelOf(Entity entity) const {
  const Entity model = animatedModelOf(entity);
  if (model < 0 || model == entity)
    return model;
  const Entity character = characterOf(model);
  return character == entity || (character < 0 && m_components.has<Hurtboxes>(entity)) ? model : -1;
}

Entity RagdollSystem::hurtboxOwner(Entity entity) const {
  // The model's own first, then its parents' (the character's), as settingsOf
  Entity owner = hurtboxModelOf(entity);
  for (int hops = 0; owner >= 0 && hops < 64; ++hops) {
    if (m_components.has<Hurtboxes>(owner))
      return owner;
    const Parent *parent = m_components.tryGet<Parent>(owner);
    owner = parent ? parent->entity : -1;
  }
  return -1;
}

bool RagdollSystem::usesHurtboxes(Entity entity) const { return hurtboxOwner(entity) >= 0; }

bool RagdollSystem::anyHurtboxes() const {
  bool any = false;
  m_components.forEachComponent<Hurtboxes>([&](Entity, Hurtboxes &) { any = true; });
  return any;
}

float RagdollSystem::hurtboxSearch(const glm::vec3 &center, float reach, float margin) const {
  constexpr float kPoseReach = 1.5f; // a pose stretches out of the bounds at rest
  float search = reach + margin;
  m_components.forEachComponent<Hurtboxes>([&](Entity owner, Hurtboxes &) {
    const Entity model = animatedModelOf(owner);
    const Transform *placed = model >= 0 ? m_components.tryGet<Transform>(model) : nullptr;
    if (!placed)
      return;
    const Mesh &mesh = m_resources.getMesh(m_components.get<Model>(model).meshHandle);
    const glm::vec3 scale = glm::abs(placed->scale);
    const float size = glm::length(glm::max(glm::abs(mesh.getBoundsMin()), glm::abs(mesh.getBoundsMax()))) *
                       std::max({scale.x, scale.y, scale.z}) * kPoseReach;
    if (glm::distance(center, placed->position) > reach + size)
      return;
    const Entity character = characterOf(model);
    const Transform *stands = m_components.tryGet<Transform>(character >= 0 ? character : owner);
    search = std::max(search, glm::distance(center, stands ? stands->position : placed->position) + 0.05f);
  });
  return search;
}

const std::vector<HurtboxShape> &RagdollSystem::shapesOf(Entity model) {
  const uint32_t mesh = m_components.get<Model>(model).meshHandle;
  const std::string asset = assetOf(model), key = cacheKey(mesh, asset);
  if (const auto it = m_shapes.find(key); it != m_shapes.end())
    return it->second;
  const std::shared_ptr<const RagdollDescription> description = describe(mesh, asset);
  return m_shapes[key] = description->humanoid ? hurtboxShapes(*description)
                                               : hurtboxShapes(*m_resources.getMesh(mesh).getAnimation());
}

std::vector<HurtboxShape> RagdollSystem::hurtboxShapesOf(Entity entity) {
  const Entity model = animatedModelOf(entity);
  return model >= 0 ? shapesOf(model) : std::vector<HurtboxShape>{};
}

std::optional<HurtboxBone> RagdollSystem::mirroredHurtbox(Entity entity, const Hurtboxes &settings,
                                                          const std::string &bone) {
  const Entity model = animatedModelOf(entity);
  if (model < 0)
    return std::nullopt;
  const std::vector<HurtboxShape> &shapes = shapesOf(model);
  return ::mirroredHurtbox(m_resources.getMesh(m_components.get<Model>(model).meshHandle).getAnimation()->skeleton,
                           shapes, settings, bone);
}

namespace {
// Placed as the ragdoll's bodies are (turnOn): the node's place and turn in the world, and the model's scale
glm::mat4 boneFrame(const glm::mat4 &world, const glm::mat4 &node) {
  const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);
  const glm::mat4 frame = world * unscaled(node);
  glm::mat4 result(glm::mat3_cast(rotationOf(frame)) * scale);
  result[3] = frame[3];
  return result;
}
} // namespace

std::optional<glm::mat4> RagdollSystem::hurtboxFrame(Entity entity, const std::string &bone) {
  const Entity model = animatedModelOf(entity);
  const Transform *transform = model >= 0 ? m_components.tryGet<Transform>(model) : nullptr;
  std::vector<glm::mat4> nodes;
  if (!transform || !m_animation.currentGlobals(model, nodes))
    return std::nullopt;
  for (const HurtboxShape &shape : shapesOf(model))
    if (shape.name == bone && shape.node >= 0 && static_cast<size_t>(shape.node) < nodes.size())
      return boneFrame(TransformSystem::calculateModelMatrix(*transform), nodes[static_cast<size_t>(shape.node)]);
  return std::nullopt;
}

bool RagdollSystem::hurtCapsules(Entity entity, std::vector<HurtCapsule> &capsules, bool withDisabled) {
  capsules.clear();
  const Entity owner = hurtboxOwner(entity), model = owner >= 0 ? hurtboxModelOf(entity) : -1;
  const Transform *transform = model >= 0 ? m_components.tryGet<Transform>(model) : nullptr;
  std::vector<glm::mat4> nodes;
  if (!transform || !m_animation.currentGlobals(model, nodes))
    return false;
  const Hurtboxes &settings = m_components.get<Hurtboxes>(owner);
  const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
  const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);
  for (const HurtboxShape &fitted : shapesOf(model)) {
    if (fitted.node < 0 || static_cast<size_t>(fitted.node) >= nodes.size())
      continue;
    const HurtboxBone *own = settings.find(fitted.name);
    const bool enabled = !own || own->enabled;
    if (!enabled && !withDisabled)
      continue;
    const HurtboxShape shape = withSettings(fitted, settings);
    const glm::mat4 frame = boneFrame(world, nodes[static_cast<size_t>(fitted.node)]);
    capsules.push_back({glm::vec3(frame * glm::vec4(shape.start, 1.0f)), glm::vec3(frame * glm::vec4(shape.tip, 1.0f)),
                        shape.radius * scale, shape.name, enabled});
  }
  return !capsules.empty();
}
