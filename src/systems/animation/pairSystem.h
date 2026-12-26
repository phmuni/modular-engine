#pragma once
// Two characters in one animation (docs/animation.md, "Paired animations"): a backstab, a riposte, a grab. One of them
// stays, the other goes to its place beside it over a few frames, and there it stays until either of their animations
// is over. Meanwhile nothing else moves or turns them (scripts, agents), and neither stands in the other's way.

#include "components/parent.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/animation/pairOptions.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

class AnimationSystem;
class PhysicsSystem;
class RagdollSystem;
class TransformSystem;

class PairSystem : public BaseSystem {
public:
  PairSystem(ComponentManager &components, PhysicsSystem &physics, AnimationSystem &animation, RagdollSystem &ragdolls,
             TransformSystem &transforms)
      : m_components(components), m_physics(physics), m_animation(animation), m_ragdolls(ragdolls),
        m_transforms(transforms) {}

  // False when they cannot now: one is gone, limp, or already in a pair. False with a `mistake` when they never could:
  // a state or a clip that is not there, an entity that is the child of another. The animations are the caller's to
  // begin (GameEntity::pair), before the next frame.
  bool start(Entity self, Entity target, const PairOptions &options, std::string &mistake);
  // Lets both go; what they play goes on
  void stop(Entity entity);
  // The other one, as start was given it; -1: none. `entity` may also be the model or the character of it.
  Entity partner(Entity entity) const;
  // The animated model of an entity (itself or the first one below it), which plays its side of a pair; -1: none
  Entity modelOf(Entity entity) const;

  // Around AnimationSystem::applyRootMotion, before physics: `restore` undoes the turns scripts and agents gave them,
  // and `update` takes over where they go
  void restore(float deltaTime);
  void update(float deltaTime);
  // Ends the pairs that are over: after the animations of the frame and what was made of their events
  void endFinished();
  // Forgets them all, telling no one: the entities were replaced wholesale
  void reset();

  // The pairs that ended since the last call, for each of the two that is still there
  struct Ended {
    Entity entity, other;
    bool broken; // before either's animation was over
  };
  std::vector<Ended> takeEnded();

private:
  struct Side {
    Entity entity = -1; // as start was given it
    Entity model = -1;  // what plays
    Entity body = -1;   // what moves
    std::string state, clip;
    float yaw = 0.0f; // the one it is held at
  };
  struct Pair {
    Side leader, follower; // who stays, and who goes to its place
    glm::vec3 offset{0.0f};
    float turn = 0.0f;   // of the target
    Parent bone;         // of the leader's model, when the follower is held by one (no component: what finds the bone)
    bool raised = false; // held in the air
    bool targetFollows = false;
    bool hold = true;
    float blendLeft = 0.0f;   // below 0: the time since it should have been there
    bool begun = false;       // the follower was sent to its place at least once
    glm::vec3 leaderAt{0.0f}; // where it was in the last frame
    // The height of the follower's place in the last frame, and that frame's length: the pose seen in a frame moved in
    // the one before
    float height = 0.0f, lastDelta = 0.0f;
  };

  bool makeSide(Entity entity, const std::string &state, const std::string &clip, Side &side,
                std::string &mistake) const;
  bool isThere(const Side &side) const;
  bool isOver(const Side &side) const;
  void end(size_t index, bool broken);
  void letGo(const Pair &pair);
  // Where the follower belongs: its yaw, and from the leader's position to its own
  void place(Pair &pair, float &yaw, glm::vec3 &away) const;
  glm::vec3 aboveFeet(Entity body) const; // from its feet to its position

  ComponentManager &m_components;
  PhysicsSystem &m_physics;
  AnimationSystem &m_animation;
  RagdollSystem &m_ragdolls;
  TransformSystem &m_transforms;
  std::vector<Pair> m_pairs;
  std::vector<Ended> m_ended;
};
