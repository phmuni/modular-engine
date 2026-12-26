// GameEntity: its animation (clips, the state machine, root motion, look-at, ragdoll, spring bones). See gameEntity.h.

#include "engine/gameEntity.h"

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/model.h"
#include "engine/engine.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/animation/pairSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include <algorithm>
#include <cmath>
#include <limits>

void GameEntity::play(const std::string &clip, float fadeSeconds, bool loop, const RootMotion &rootMotion) {
  if (!m_engine)
    return;
  Animator *animator = m_engine->tryGet<Animator>(m_id);
  if (!animator) {
    animator = &m_engine->addComponent<Animator>(m_id);
    fadeSeconds = 0.0f; // nothing to fade from
  }
  const Model *model = m_engine->tryGet<Model>(m_id);
  const MeshAnimation *animation = model ? system<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr;
  if (AnimationStateMachine *machine = m_engine->tryGet<AnimationStateMachine>(m_id)) {
    machine->manual = true; // the machine keeps its state but leaves the Animator alone until it changes state
    system<AnimationSystem>().closeWindows(m_id, AnimationGraph::kBaseLayer); // no clip of its own
  }
  if (animation && !clip.empty() && animation->findClip(clip) < 0)
    LOG_W("[Entity] play: m_id %d's model has no clip \"%s\"", m_id, clip.c_str());
  const bool same = animator->clip == clip && animator->playing && animator->blend.empty();
  animator->loop = loop;
  animator->playing = true;
  if (same) {
    if (animator->driven) // by a state's "time" parameter until now
      animator->speed = 1.0f;
    animator->driven = false;
    animator->rootMotion = rootMotion;
    return; // already playing it: keep going rather than restart
  }
  system<AnimationSystem>().crossfade(m_id, *animator, animation, clip, fadeSeconds, loop, 0, rootMotion);
}

std::vector<std::string> GameEntity::clips() const {
  if (!m_engine)
    return {};
  std::vector<std::string> names;
  const Model *model = m_engine->tryGet<Model>(m_id);
  if (const MeshAnimation *animation =
          model ? system<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr)
    for (const AnimationClip &clip : animation->clips)
      names.push_back(clip.name);
  return names;
}

bool GameEntity::addClips(const std::string &file, const ClipSharing::Options &options) {
  if (!m_engine)
    return false;
  const Model *model = m_engine->tryGet<Model>(m_id);
  MeshAnimation *animation = model ? system<ResourceSystem>().getMesh(model->meshHandle).editAnimation() : nullptr;
  if (!animation) {
    LOG_W("[Entity] addClips: m_id %d has no animated model", m_id);
    return false;
  }
  const bool added = ClipSharing::addFrom(*animation, file, options);
  system<AnimationSystem>().clipsChanged();
  return added;
}

std::vector<std::string> GameEntity::bones() const {
  if (!m_engine)
    return {};
  std::vector<std::string> names;
  Entity modelEntity = m_engine->has<Model>(m_id) ? m_id : -1;
  if (modelEntity < 0 || !system<ResourceSystem>().getMesh(m_engine->get<Model>(modelEntity).meshHandle).getAnimation())
    modelEntity = system<RagdollSystem>().animatedModelOf(m_id);
  const Model *model = modelEntity >= 0 ? m_engine->tryGet<Model>(modelEntity) : nullptr;
  if (const MeshAnimation *animation =
          model ? system<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr)
    for (const SkeletonNode &node : animation->skeleton.nodes)
      if (!node.name.empty())
        names.push_back(node.name);
  return names;
}

void GameEntity::setAnimator(const std::string &path) {
  if (!valid())
    return;
  if (path.empty()) {
    system<AnimationSystem>().closeAllWindows(m_id);
    m_engine->removeComponent<AnimationStateMachine>(m_id);
    return;
  }
  AnimationStateMachine *machine = m_engine->tryGet<AnimationStateMachine>(m_id);
  if (!machine)
    machine = &m_engine->addComponent<AnimationStateMachine>(m_id);
  machine->path = path;
  auto &animationSystem = system<AnimationSystem>();
  animationSystem.restartMachine(m_id);
}

void GameEntity::setParam(const std::string &name, float value) {
  if (!m_engine)
    return;
  AnimationStateMachine *machine = m_engine->tryGet<AnimationStateMachine>(m_id);
  if (!machine) {
    LOG_W("[Entity] setParam: m_id %d has no animation state machine", m_id);
    return;
  }
  const auto graph = system<AnimationSystem>().graph(machine->path);
  // With a file that did not load there is nothing to check the name against: the value is kept for when it does
  if (graph && !graph->params.count(name)) {
    LOG_W("[Entity] setParam: %s has no parameter \"%s\"", machine->path.c_str(), name.c_str());
    return;
  }
  machine->params[name] = value;
}

void GameEntity::setParam(const std::string &name, bool value) { setParam(name, value ? 1.0f : 0.0f); }

void GameEntity::trigger(const std::string &name) { setParam(name, 1.0f); }

float GameEntity::param(const std::string &name) const {
  if (!m_engine)
    return 0.0f;
  const AnimationStateMachine *machine = m_engine->tryGet<AnimationStateMachine>(m_id);
  if (!machine)
    return 0.0f;
  auto value = machine->params.find(name);
  return value != machine->params.end() ? value->second : 0.0f;
}

std::string GameEntity::animationState() const { return animationLayerState(std::string()); }

std::string GameEntity::animationLayerState(const std::string &layer) const {
  if (!m_engine || !m_engine->tryGet<AnimationStateMachine>(m_id))
    return std::string();
  system<AnimationSystem>().startMachine(m_id); // a scene's machine starts with the next frame
  const AnimationStateMachine &machine = *m_engine->tryGet<AnimationStateMachine>(m_id);
  if (layer.empty() || layer == AnimationGraph::kBaseLayer)
    return machine.state;
  for (const AnimationStateMachine::LayerState &running : machine.layers)
    if (running.name == layer)
      return running.state;
  return std::string();
}

bool GameEntity::inAnimationWindow(const std::string &name) const {
  return m_engine && system<AnimationSystem>().inWindow(m_id, name);
}

bool GameEntity::rootMotionActive() const { return m_engine && system<AnimationSystem>().rootMotionActive(m_id); }

glm::vec3 GameEntity::rootMotionDelta() const {
  return m_engine ? system<AnimationSystem>().rootMotionDelta(m_id) : glm::vec3(0.0f);
}

Entity GameEntity::animatedModel() const { return m_engine ? system<RagdollSystem>().animatedModelOf(m_id) : -1; }

void GameEntity::lookAt(const glm::vec3 &target, const LookAtOptions &options) {
  if (const Entity model = animatedModel(); model >= 0)
    system<AnimationSystem>().lookAtPoint(model, target, options);
}

void GameEntity::lookAt(const GameEntity &target, const LookAtOptions &options) {
  if (const Entity model = animatedModel(); model >= 0)
    system<AnimationSystem>().lookAtEntity(model, target.m_id, options);
}

void GameEntity::stopLookAt() {
  if (const Entity model = animatedModel(); model >= 0)
    system<AnimationSystem>().clearLookAt(model);
}

bool GameEntity::isLookingAt() const {
  const Entity model = animatedModel();
  return model >= 0 && system<AnimationSystem>().isLookingAt(model);
}

bool GameEntity::pair(const GameEntity &target, const PairOptions &options) {
  if (!valid() || !target.valid())
    return false;
  if (navLink().valid() || target.navLink().valid())
    return false;
  PairSystem &pairs = system<PairSystem>();
  std::string mistake;
  if (!pairs.start(m_id, target.m_id, options, mistake)) {
    if (!mistake.empty())
      LOG_W("[Entity] pair: %s with %s: %s", describe().c_str(), target.describe().c_str(), mistake.c_str());
    return false;
  }
  const auto begin = [&](Entity model, const std::string &state, const std::string &clip) {
    if (!state.empty()) {
      system<AnimationSystem>().playState(model, state, options.fade);
    } else if (!clip.empty()) {
      GameEntity(*m_engine, model).play(clip, options.fade, false);
      m_engine->get<Animator>(model).time = 0.0f; // from its start, also when it was playing it
    }
  };
  begin(pairs.modelOf(m_id), options.state, options.clip);
  begin(pairs.modelOf(target.m_id), options.targetState, options.targetClip);
  return true;
}

void GameEntity::stopPair() {
  if (m_engine)
    system<PairSystem>().stop(m_id);
}

GameEntity GameEntity::pairedWith() const {
  const Entity other = m_engine ? system<PairSystem>().partner(m_id) : -1;
  return other != -1 ? GameEntity(*m_engine, other) : GameEntity();
}

bool GameEntity::ragdoll(bool on, const RagdollOptions &options) {
  return m_engine && system<RagdollSystem>().set(m_id, on, options);
}

bool GameEntity::isRagdoll() const { return m_engine && system<RagdollSystem>().isRagdoll(m_id); }

void GameEntity::setRagdollSettings(const RagdollSettings &settings) {
  if (!m_engine)
    return;
  RagdollSettings &target = m_engine->has<RagdollSettings>(m_id) ? m_engine->get<RagdollSettings>(m_id)
                                                                 : m_engine->addComponent<RagdollSettings>(m_id);
  // `started` is the runtime record that startLimp already happened: changing the settings must not make a character
  // that went limp (or got up since) go limp again. Only turning startLimp on anew arms it again.
  const bool started = target.started && !(settings.startLimp && !target.startLimp);
  target = settings;
  target.started = started;
  if (!(target.massScale > 0.0f)) {
    LOG_W("[Ragdoll] massScale must be greater than 0 (was %g): 0.01 is used", static_cast<double>(target.massScale));
    target.massScale = 0.01f;
  }
}

void GameEntity::removeRagdollSettings() {
  if (m_engine)
    m_engine->removeComponent<RagdollSettings>(m_id);
}

void GameEntity::setHurtboxes(const Hurtboxes &settings) {
  if (!valid())
    return;
  Hurtboxes &target =
      m_engine->has<Hurtboxes>(m_id) ? m_engine->get<Hurtboxes>(m_id) : m_engine->addComponent<Hurtboxes>(m_id);
  target = settings;
  // A number that is not finite could not be saved: the fit is kept instead
  const auto finite = [](const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
  for (HurtboxBone &bone : target.bones)
    if (!finite(bone.start) || !finite(bone.tip) || !std::isfinite(bone.radius)) {
      LOG_W("[Entity] setHurtboxes: the capsule of \"%s\" is not finite; it is as fitted", bone.bone.c_str());
      const HurtboxBone fitted;
      bone.custom = false;
      bone.start = fitted.start;
      bone.tip = fitted.tip;
      bone.radius = fitted.radius;
    }
  if (!(target.scale > 0.0f) || !std::isfinite(target.scale)) {
    LOG_W("[Entity] setHurtboxes: scale must be greater than 0 (was %g): 1 is used", static_cast<double>(target.scale));
    target.scale = 1.0f;
  }
}

void GameEntity::removeHurtboxes() {
  if (m_engine)
    m_engine->removeComponent<Hurtboxes>(m_id);
}

std::vector<std::string> GameEntity::hurtboxBones() const {
  std::vector<std::string> bones;
  if (m_engine)
    for (HurtboxShape &shape : system<RagdollSystem>().hurtboxShapesOf(m_id))
      bones.push_back(std::move(shape.name));
  return bones;
}

bool GameEntity::setHurtboxEnabled(const std::string &bone, bool enabled) {
  const Entity owner = m_engine ? system<RagdollSystem>().hurtboxOwner(m_id) : -1;
  const std::vector<std::string> bones = owner >= 0 ? hurtboxBones() : std::vector<std::string>{};
  if (std::find(bones.begin(), bones.end(), bone) == bones.end()) {
    LOG_W("[Entity] setHurtboxEnabled: entity %d has no hurtbox on \"%s\"", m_id, bone.c_str());
    return false;
  }
  m_engine->get<Hurtboxes>(owner).edit(bone).enabled = enabled;
  return true;
}

bool GameEntity::isHurtboxEnabled(const std::string &bone) const {
  const Entity owner = m_engine ? system<RagdollSystem>().hurtboxOwner(m_id) : -1;
  const std::vector<std::string> bones = owner >= 0 ? hurtboxBones() : std::vector<std::string>{};
  if (std::find(bones.begin(), bones.end(), bone) == bones.end())
    return false;
  const HurtboxBone *own = m_engine->get<Hurtboxes>(owner).find(bone);
  return !own || own->enabled;
}

void GameEntity::setSpringBones(const SpringBones &springs) {
  if (!valid())
    return;
  SpringBones &target =
      m_engine->has<SpringBones>(m_id) ? m_engine->get<SpringBones>(m_id) : m_engine->addComponent<SpringBones>(m_id);
  target = springs;
  if (!m_engine->has<Animator>(m_id))
    m_engine->addComponent<Animator>(m_id);
}

void GameEntity::removeSpringBones() {
  if (m_engine)
    m_engine->removeComponent<SpringBones>(m_id);
}

void GameEntity::resetSpringBones() {
  if (m_engine)
    system<AnimationSystem>().resetSpringBones(m_id);
}
