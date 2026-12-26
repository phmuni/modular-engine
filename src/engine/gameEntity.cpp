// The game API's entity handle: see gameEntity.h.

#include "engine/gameEntity.h"

#include "components/animationStateMachine.h"
#include "components/audioSource.h"
#include "components/behavior.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/hitbox.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "components/navAgent.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/saveId.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameProgress.h"
#include "foundation/logger.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>

bool GameEntity::valid() const { return m_engine && m_id >= 0 && m_engine->getEntityManager().isAlive(m_id); }

bool GameEntity::isRuntime() const { return valid() && m_engine->getEntityManager().isRuntime(m_id); }

std::string GameEntity::saveId() const {
  const SaveId *saveId = valid() ? m_engine->tryGet<SaveId>(m_id) : nullptr;
  return saveId ? saveId->id : std::string();
}

bool GameEntity::respawns() const {
  const SaveId *saveId = valid() ? m_engine->tryGet<SaveId>(m_id) : nullptr;
  return saveId && saveId->respawns;
}

void GameEntity::setRespawns(bool respawns) {
  if (!valid())
    return;
  if (SaveId *saveId = m_engine->tryGet<SaveId>(m_id))
    saveId->respawns = respawns;
  else if (respawns)
    m_engine->getComponentManager().addInPlace<SaveId>(m_id, SaveId{std::string(), true});
}

bool GameEntity::setSavedState(const std::string &key, const nlohmann::json &value) {
  const std::string id = saveId();
  const std::string scene = valid() ? m_engine->save().sceneNameOf(m_id) : std::string();
  if (id.empty() || scene.empty()) {
    LOG_W("[Save] setSavedState(\"%s\") on %s: only entities of a saved scene file are kept in save games", key.c_str(),
          describe().c_str());
    return false;
  }
  if (m_engine->save().slots().slot() < 1) {
    LOG_W("[Save] setSavedState(\"%s\") on %s: no save slot in use (pick one with useSaveSlot / save.useSlot)",
          key.c_str(), describe().c_str());
    return false;
  }
  m_engine->save().slots().setState(scene, id, respawns(), key, value);
  return true;
}

nlohmann::json GameEntity::savedState(const std::string &key) const {
  const std::string id = saveId();
  const std::string scene = valid() ? m_engine->save().sceneNameOf(m_id) : std::string();
  if (id.empty() || scene.empty())
    return nullptr;
  return m_engine->save().slots().state(scene, id, key);
}

std::string GameEntity::describe() const {
  const Name *name = m_engine ? m_engine->tryGet<Name>(m_id) : nullptr;
  return "Entity " + std::to_string(m_id) + (name ? " (" + name->name + ")" : "");
}

std::string GameEntity::name() const {
  const Name *name = m_engine ? m_engine->tryGet<Name>(m_id) : nullptr;
  return name ? name->name : std::string();
}

void GameEntity::setName(const std::string &name) {
  if (Name *existing = m_engine ? m_engine->tryGet<Name>(m_id) : nullptr)
    existing->name = name;
}

Transform *GameEntity::transform() const { return m_engine ? m_engine->tryGet<Transform>(m_id) : nullptr; }
Light *GameEntity::light() const { return m_engine ? m_engine->tryGet<Light>(m_id) : nullptr; }
ParticleEmitter *GameEntity::particles() const { return m_engine ? m_engine->tryGet<ParticleEmitter>(m_id) : nullptr; }

ParticleEmitter *GameEntity::addParticles() {
  if (!valid())
    return nullptr;
  if (ParticleEmitter *existing = particles())
    return existing;
  return &m_engine->getComponentManager().addInPlace<ParticleEmitter>(m_id);
}

void GameEntity::removeParticles() {
  if (m_engine)
    m_engine->removeComponent<ParticleEmitter>(m_id);
}

void GameEntity::burst(int count) {
  if (valid())
    system<ParticleSystem>().burst(m_id, count);
}

void GameEntity::clearParticles() {
  if (valid())
    system<ParticleSystem>().clear(m_id);
}

Trail *GameEntity::trail() const { return m_engine ? m_engine->tryGet<Trail>(m_id) : nullptr; }

Trail *GameEntity::addTrail() {
  if (!valid())
    return nullptr;
  if (Trail *existing = trail())
    return existing;
  Trail &added = m_engine->getComponentManager().addInPlace<Trail>(m_id);
  if (const Hitbox *hitbox = m_engine->tryGet<Hitbox>(m_id)) {
    added.start = hitbox->start;
    added.tip = hitbox->tip;
  }
  return &added;
}

void GameEntity::removeTrail() {
  if (m_engine)
    m_engine->removeComponent<Trail>(m_id);
}

bool GameEntity::hasScript() const { return has("Script"); }
bool GameEntity::has(std::string_view component) const {
  if (!m_engine)
    return false;
  if (component == "Model")
    return m_engine->has<Model>(m_id);
  if (component == "RigidBody")
    return m_engine->has<RigidBody>(m_id);
  if (component == "CharacterController")
    return m_engine->has<CharacterController>(m_id);
  if (component == "Light")
    return m_engine->has<Light>(m_id);
  if (component == "Camera")
    return m_engine->has<Camera>(m_id);
  if (component == "Animator")
    return m_engine->has<Animator>(m_id);
  if (component == "AnimationStateMachine")
    return m_engine->has<AnimationStateMachine>(m_id);
  if (component == "Script")
    return m_engine->has<Script>(m_id);
  if (component == "Transform")
    return m_engine->has<Transform>(m_id);
  if (component == "AudioSource")
    return m_engine->has<AudioSource>(m_id);
  if (component == "ReverbZone")
    return m_engine->has<ReverbZone>(m_id);
  if (component == "Skybox")
    return m_engine->has<Skybox>(m_id);
  if (component == "Cubemap")
    return m_engine->has<Cubemap>(m_id);
  if (component == "LightProbeVolume")
    return m_engine->has<LightProbeVolume>(m_id);
  if (component == "FarModel")
    return m_engine->has<FarModel>(m_id);
  if (component == "Decal")
    return m_engine->has<Decal>(m_id);
  if (component == "Terrain")
    return m_engine->has<Terrain>(m_id);
  if (component == "Lightmap")
    return m_engine->has<Lightmap>(m_id);
  if (component == "Joint")
    return m_engine->has<Joint>(m_id);
  if (component == "Hitbox")
    return m_engine->has<Hitbox>(m_id);
  if (component == "Ragdoll")
    return m_engine->has<RagdollSettings>(m_id);
  if (component == "Hurtboxes")
    return m_engine->has<Hurtboxes>(m_id);
  if (component == "SpringBones")
    return m_engine->has<SpringBones>(m_id);
  if (component == "Parent")
    return m_engine->has<Parent>(m_id);
  if (component == "NavAgent")
    return m_engine->has<NavAgent>(m_id);
  if (component == "NavLink")
    return m_engine->has<NavLink>(m_id);
  if (component == "Behavior")
    return m_engine->has<Behavior>(m_id);
  if (component == "Collision")
    return m_engine->has<Collision>(m_id);
  if (component == "ParticleEmitter")
    return m_engine->has<ParticleEmitter>(m_id);
  if (component == "Trail")
    return m_engine->has<Trail>(m_id);
  if (component == "Hidden")
    return m_engine->has<Hidden>(m_id);
  if (component == "CameraRig")
    return m_engine->has<CameraRig>(m_id);
  if (component == "Tags")
    return m_engine->has<Tags>(m_id);
  for (const ReflectedComponent &reflected : m_engine->m_reflectedComponents)
    if (reflected.name == component)
      return reflected.get && reflected.get(m_engine->getComponentManager(), m_id) != nullptr;
  return false;
}

void GameEntity::addTag(const std::string &tag) {
  if (tag.empty() || !valid() || hasTag(tag))
    return;
  Tags *existing = m_engine->tryGet<Tags>(m_id);
  (existing ? *existing : m_engine->getComponentManager().addInPlace<Tags>(m_id)).tags.push_back(tag);
}

void GameEntity::removeTag(const std::string &tag) {
  Tags *existing = m_engine ? m_engine->tryGet<Tags>(m_id) : nullptr;
  if (!existing)
    return;
  existing->tags.erase(std::remove(existing->tags.begin(), existing->tags.end(), tag), existing->tags.end());
  if (existing->tags.empty())
    m_engine->removeComponent<Tags>(m_id);
}

bool GameEntity::hasTag(const std::string &tag) const {
  const Tags *existing = m_engine ? m_engine->tryGet<Tags>(m_id) : nullptr;
  return existing && std::find(existing->tags.begin(), existing->tags.end(), tag) != existing->tags.end();
}

std::vector<std::string> GameEntity::tags() const {
  const Tags *existing = m_engine ? m_engine->tryGet<Tags>(m_id) : nullptr;
  return existing ? existing->tags : std::vector<std::string>();
}

glm::vec3 GameEntity::position() const {
  const Transform *t = transform();
  return t ? t->position : glm::vec3(0.0f);
}

void GameEntity::setPosition(const glm::vec3 &position) {
  if (Transform *t = transform())
    t->position = position;
}

glm::vec3 GameEntity::rotation() const {
  const Transform *t = transform();
  return t ? t->rotation : glm::vec3(0.0f);
}

void GameEntity::setRotation(const glm::vec3 &rotation) {
  if (Transform *t = transform())
    t->rotation = rotation;
}

glm::vec3 GameEntity::scale() const {
  const Transform *t = transform();
  return t ? t->scale : glm::vec3(1.0f);
}

void GameEntity::setScale(const glm::vec3 &scale) {
  if (Transform *t = transform())
    t->scale = scale;
}

glm::vec3 GameEntity::forward() const {
  const Transform *t = transform();
  const float yaw = t ? glm::radians(t->rotation.y) : 0.0f;
  return glm::vec3(-std::sin(yaw), 0.0f, -std::cos(yaw));
}

glm::vec3 GameEntity::right() const {
  const Transform *t = transform();
  const float yaw = t ? glm::radians(t->rotation.y) : 0.0f;
  return glm::vec3(std::cos(yaw), 0.0f, -std::sin(yaw));
}

void GameEntity::destroy() {
  if (!valid())
    return;
  // The game destroying a scene m_id is progress the save slot in use keeps (an enemy killed, an item taken): scenes
  // loaded later come without it. Its children go with it, and are recorded too. No slot chosen: nothing is kept.
  GameProgress &progress = system<GameProgress>();
  if (!m_engine->editing().isFrozen() && progress.slot() >= 1) {
    std::vector<Entity> gone = system<TransformSystem>().getDescendants(m_engine->getComponentManager(), m_id);
    gone.push_back(m_id);
    for (Entity each : gone)
      if (const SaveId *saveId = m_engine->getComponentManager().tryGet<SaveId>(each); saveId && !saveId->id.empty())
        progress.markDestroyed(m_engine->save().sceneNameOf(each), saveId->id, saveId->respawns);
  }
  system<SceneSystem>().destroyEntity(m_id);
}

GameEntity GameEntity::parent() const {
  if (!valid())
    return GameEntity();
  const Entity parent = system<TransformSystem>().getParent(m_engine->getComponentManager(), m_id);
  return parent == -1 ? GameEntity() : GameEntity(*m_engine, parent);
}

bool GameEntity::setParent(const GameEntity &parent) {
  return m_engine && system<TransformSystem>().setParent(m_engine->getComponentManager(), m_id, parent.m_id);
}

std::vector<GameEntity> GameEntity::children() const {
  std::vector<GameEntity> list;
  if (!m_engine)
    return list;
  for (Entity child : system<TransformSystem>().getChildren(m_engine->getComponentManager(), m_id))
    list.emplace_back(*m_engine, child);
  return list;
}

bool GameEntity::attachTo(const GameEntity &target, const std::string &bone, const AttachOptions &options) {
  return m_engine &&
         system<TransformSystem>().attachTo(m_engine->getComponentManager(), m_id, target.m_id, bone, options);
}

void GameEntity::detach() { setParent(GameEntity()); }

std::string GameEntity::attachedBone() const {
  return m_engine ? system<TransformSystem>().getAttachedBone(m_engine->getComponentManager(), m_id) : std::string();
}

glm::vec3 GameEntity::velocity() const {
  return m_engine ? m_engine->physicsSystem().getLinearVelocity(m_id) : glm::vec3(0.0f);
}

void GameEntity::setVelocity(const glm::vec3 &velocity) {
  if (m_engine)
    m_engine->physicsSystem().setLinearVelocity(m_id, velocity);
}

void GameEntity::impulse(const glm::vec3 &impulse) {
  if (m_engine)
    m_engine->physicsSystem().addImpulse(m_id, impulse);
}

void GameEntity::force(const glm::vec3 &force) {
  if (m_engine)
    m_engine->physicsSystem().addForce(m_id, force);
}

glm::vec3 GameEntity::angularVelocity() const {
  return m_engine ? glm::degrees(m_engine->physicsSystem().getAngularVelocity(m_id)) : glm::vec3(0.0f);
}

void GameEntity::setAngularVelocity(const glm::vec3 &degreesPerSecond) {
  if (m_engine)
    m_engine->physicsSystem().setAngularVelocity(m_id, glm::radians(degreesPerSecond));
}

void GameEntity::torque(const glm::vec3 &torque) {
  if (m_engine)
    m_engine->physicsSystem().addTorque(m_id, torque);
}

void GameEntity::angularImpulse(const glm::vec3 &impulse) {
  if (m_engine)
    m_engine->physicsSystem().addAngularImpulse(m_id, impulse);
}

void GameEntity::impulseAt(const glm::vec3 &impulse, const glm::vec3 &worldPoint) {
  if (m_engine)
    m_engine->physicsSystem().addImpulseAt(m_id, impulse, worldPoint);
}

void GameEntity::forceAt(const glm::vec3 &force, const glm::vec3 &worldPoint) {
  if (m_engine)
    m_engine->physicsSystem().addForceAt(m_id, force, worldPoint);
}

void GameEntity::setJoint(const Joint &joint) {
  if (!m_engine)
    return;
  m_engine->getComponentManager().addInPlace<Joint>(m_id) = joint;
  m_engine->physicsSystem().forgetJointBreak(m_id); // a broken one is built again, even with the same values
}

void GameEntity::setReverbZone(const ReverbZone &zone) {
  if (m_engine)
    m_engine->getComponentManager().addInPlace<ReverbZone>(m_id) = zone;
}

void GameEntity::removeReverbZone() {
  if (m_engine)
    m_engine->removeComponent<ReverbZone>(m_id);
}

void GameEntity::removeJoint() {
  if (m_engine)
    m_engine->removeComponent<Joint>(m_id);
}

bool GameEntity::hasJoint() const { return m_engine && m_engine->tryGet<Joint>(m_id) != nullptr; }

bool GameEntity::isJointBroken() const { return m_engine && m_engine->physicsSystem().isJointBroken(m_id); }

float GameEntity::jointAngle() const { return m_engine ? m_engine->physicsSystem().getJointAngle(m_id) : 0.0f; }

float GameEntity::jointPosition() const { return m_engine ? m_engine->physicsSystem().getJointPosition(m_id) : 0.0f; }

void GameEntity::setJointMotorSpeed(float speed) {
  if (Joint *joint = m_engine ? m_engine->tryGet<Joint>(m_id) : nullptr) {
    joint->motor = JointMotor::Velocity;
    joint->motorSpeed = speed;
  } else if (m_engine) {
    LOG_W("[Entity] %s has no Joint to drive (setJoint adds one)", describe().c_str());
  }
}

void GameEntity::setJointMotorTarget(float target) {
  if (Joint *joint = m_engine ? m_engine->tryGet<Joint>(m_id) : nullptr) {
    joint->motor = JointMotor::Position;
    joint->motorTarget = target;
  } else if (m_engine) {
    LOG_W("[Entity] %s has no Joint to drive (setJoint adds one)", describe().c_str());
  }
}

void GameEntity::stopJointMotor() {
  if (Joint *joint = m_engine ? m_engine->tryGet<Joint>(m_id) : nullptr)
    joint->motor = JointMotor::Off;
}

bool GameEntity::moveTo(const glm::vec3 &point) {
  if (!m_engine)
    return false;
  if (!m_engine->tryGet<NavAgent>(m_id)) {
    LOG_W("[Entity] %s has no NavAgent to move (add the component)", describe().c_str());
    return false;
  }
  return m_engine->navigationSystem().moveAgent(m_id, point);
}

void GameEntity::stopMoving() {
  if (m_engine)
    m_engine->navigationSystem().stopAgent(m_id);
}

std::string GameEntity::agentState() const {
  switch (m_engine ? m_engine->navigationSystem().agentState(m_id) : AgentState::Idle) {
  case AgentState::Moving:
    return "moving";
  case AgentState::Arrived:
    return "arrived";
  case AgentState::Unreachable:
    return "unreachable";
  case AgentState::Idle:
    break;
  }
  return "idle";
}

glm::vec3 GameEntity::agentVelocity() const {
  return m_engine ? m_engine->navigationSystem().agentVelocity(m_id) : glm::vec3(0.0f);
}

void GameEntity::setAgentSpeed(float speed) {
  if (NavAgent *agent = m_engine ? m_engine->tryGet<NavAgent>(m_id) : nullptr)
    agent->maxSpeed = std::max(speed, 0.0f);
  else if (m_engine)
    LOG_W("[Entity] %s has no NavAgent to set the speed of", describe().c_str());
}

void GameEntity::setNavLink(const NavLink &link) {
  if (m_engine)
    m_engine->getComponentManager().addInPlace<NavLink>(m_id) = link;
}

void GameEntity::removeNavLink() {
  if (m_engine)
    m_engine->removeComponent<NavLink>(m_id);
}

GameEntity GameEntity::navLink() const {
  return m_engine ? m_engine->entity(m_engine->navigationSystem().agentLink(m_id)) : GameEntity();
}

bool GameEntity::finishNavLink() { return m_engine && m_engine->navigationSystem().finishLink(m_id); }

bool GameEntity::climb(const GameEntity &ladder, float reach) {
  return valid() && ladder.valid() && !pairedWith().valid() &&
         m_engine->navigationSystem().climb(m_id, ladder.id(), reach);
}

void GameEntity::setClimbSpeed(float speed) {
  if (m_engine)
    m_engine->navigationSystem().setClimbSpeed(m_id, speed);
}

std::optional<LadderPlace> GameEntity::climbing() const {
  return m_engine ? m_engine->navigationSystem().climbing(m_id) : std::nullopt;
}

float GameEntity::distanceTo(const GameEntity &other) const { return glm::distance(position(), other.position()); }

std::string GameEntity::layer() const {
  if (!m_engine)
    return CollisionLayers::kDefaultLayer;
  if (const CharacterController *character = m_engine->tryGet<CharacterController>(m_id))
    return character->layer;
  if (const RigidBody *body = m_engine->tryGet<RigidBody>(m_id))
    return body->layer;
  if (const Collision *collision = m_engine->tryGet<Collision>(m_id))
    return collision->layer;
  return CollisionLayers::kDefaultLayer;
}

void GameEntity::setLayer(const std::string &layer) {
  if (!m_engine)
    return;
  if (m_engine->physics().layers().indexOf(layer) < 0) {
    LOG_W("[Entity] %s: \"%s\" is not a collision layer (engine.physics().layers().add defines one)",
          describe().c_str(), layer.c_str());
    return;
  }
  CharacterController *character = m_engine->tryGet<CharacterController>(m_id);
  RigidBody *body = m_engine->tryGet<RigidBody>(m_id);
  Collision *collision = m_engine->tryGet<Collision>(m_id);
  if (!character && !body && !collision)
    LOG_W("[Entity] %s has no RigidBody, CharacterController or Collision to put on layer \"%s\"", describe().c_str(),
          layer.c_str());
  if (character)
    character->layer = layer;
  if (body)
    body->layer = layer;
  if (collision)
    collision->layer = layer;
}

void GameEntity::move(const glm::vec3 &velocity) {
  if (CharacterController *character = m_engine ? m_engine->tryGet<CharacterController>(m_id) : nullptr)
    character->move = velocity;
}

void GameEntity::jump(float speed) {
  if (CharacterController *character = m_engine ? m_engine->tryGet<CharacterController>(m_id) : nullptr)
    character->jump = speed;
}

bool GameEntity::onGround() const {
  const CharacterController *character = m_engine ? m_engine->tryGet<CharacterController>(m_id) : nullptr;
  return character && character->onGround;
}

bool GameEntity::bakeCubemap() { return m_engine && m_engine->bakeCubemap(m_id); }

bool GameEntity::refreshCubemap() { return m_engine && m_engine->refreshCubemap(m_id); }

bool GameEntity::isCubemapStale() const {
  if (!m_engine)
    return false;
  Cubemaps &probes = system<RenderSystem>().cubemaps();
  probes.update(m_engine->getComponentManager()); // so a probe moved this frame is compared as it is now
  return probes.isStale(m_id);
}

bool GameEntity::teleport(const glm::vec3 &position, const TeleportOptions &options) {
  return m_engine && m_engine->teleport(m_id, position, options);
}

void GameEntity::playAudio() {
  AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  if (!source)
    return;
  if (source->paused && source->playing) {
    source->paused = false; // continue from where it was held
    return;
  }
  source->paused = false;
  source->playing = true;
  source->rewind = true;
}

void GameEntity::stopAudio() {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr) {
    source->playing = false;
    source->paused = false;
    source->rewind = true;
  }
}

void GameEntity::pauseAudio() {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr)
    source->paused = source->playing;
}

bool GameEntity::isAudioPlaying() const {
  const AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  return source && source->playing && !source->paused;
}

float GameEntity::audioVolume() const {
  const AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  return source ? source->volume : 0.0f;
}

void GameEntity::setAudioVolume(float volume) {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr)
    source->volume = std::max(volume, 0.0f);
}

float GameEntity::audioPitch() const {
  const AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  return source ? source->pitch : 1.0f;
}

void GameEntity::setAudioPitch(float pitch) {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr)
    source->pitch = std::max(pitch, 0.01f);
}

bool GameEntity::audioLoop() const {
  const AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  return source && source->loop;
}

void GameEntity::setAudioLoop(bool loop) {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr)
    source->loop = loop;
}

bool GameEntity::audioOcclusion() const {
  const AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr;
  return source && source->occlusion;
}

void GameEntity::setAudioOcclusion(bool occlusion) {
  if (AudioSource *source = m_engine ? m_engine->tryGet<AudioSource>(m_id) : nullptr)
    source->occlusion = occlusion;
}

uint32_t GameEntity::sound(const std::string &path, float volume, float pitch) {
  return m_engine ? m_engine->sound().playAt(path, position(), volume, pitch) : 0;
}
