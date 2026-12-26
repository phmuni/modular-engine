#pragma once
// Physics with Jolt: RigidBody and CharacterController components become Jolt bodies and characters.
//
// Each update the system creates bodies for new components and removes those of destroyed entities, hands Transforms
// that game code or the editor moved over to the simulation, steps it in fixed 1/60 s steps, and writes the result
// back into the Transforms of dynamic bodies and characters. Changing a RigidBody's settings (or the entity's scale)
// rebuilds its body; changing its layer (or the layer matrix) does not, the live body is moved to the new layer.
// Joint components become Jolt constraints between two bodies (or a body and the world), built once both bodies exist
// and built again when the Joint changes or either body is rebuilt or moved by game code or the editor.
// Which bodies and characters collide follows CollisionLayers. Jolt itself stays inside physicsSystem.cpp.

#include "components/rigidBody.h"
#include "foundation/collisionLayers.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/physics/collisionSystem.h"
#include <functional>
#include <future>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <optional>
#include <vector>

class ResourceSystem;
class TransformSystem;

struct PhysicsContact {
  Entity a;
  Entity b;
  glm::vec3 point;  // world space
  glm::vec3 normal; // from a toward b
};

// Two bodies that stopped touching
struct PhysicsContactEnd {
  Entity a;
  Entity b;
};

// A joint that broke (Joint::breakForce / breakTorque): what it held in the step it broke, in N and N*m
struct PhysicsJointBreak {
  Entity entity;
  float force;
  float torque;
};

class PhysicsSystem : public BaseSystem {
public:
  PhysicsSystem(ComponentManager &componentManager, ResourceSystem &resourceSystem, TransformSystem &transformSystem,
                const CollisionLayers &layers);
  ~PhysicsSystem();

  // Syncs bodies with the components and advances the simulation by deltaTime (0, while paused: no step)
  void update(float deltaTime);
  // On, Transforms of dynamic bodies and characters show the simulation between its last two steps (up to one step
  // late), so they move smoothly at any frame rate. Off: each frame shows the last step as it is. The engine turns it
  // on, except in --deterministic runs. Lua: physics.setInterpolation / physics.interpolation.
  void setInterpolation(bool on);
  bool interpolation() const;
  // Creates the bodies of components added since the last update right now, so queries see them (for game code that
  // builds something from the physics world in its first frame, like the navigation map)
  void syncBodies();
  // The shapes made from a model's triangles (ConvexHull, Mesh) take the longest to build of all a body needs: up to a
  // millisecond each. prepareShapes builds them on worker threads for bodies that are about to exist, and
  // adoptShapes hands them over, so creating those bodies only looks them up. What was not prepared is built when its
  // body is, as ever; bodies with the same model, shape and scale share one.
  // The shape a body really gets: Jolt simulates convex shapes only, so a mesh cannot fall
  static BodyShape shapeFor(BodyShape shape, BodyType type) {
    return shape == BodyShape::Mesh && type == BodyType::Dynamic ? BodyShape::ConvexHull : shape;
  }
  struct ShapeRequest {
    uint32_t mesh; // of ResourceSystem
    BodyShape shape;
    glm::vec3 scale; // the entity's, in the world
  };
  class PreparedShapes {
  public:
    ~PreparedShapes(); // stops the work that is not done
    bool ready() const;

  private:
    friend class PhysicsSystem;
    PreparedShapes();
    struct Work;
    std::shared_ptr<Work> m_work;
    std::vector<std::future<void>> m_threads;
  };
  // Null when there is nothing to build
  std::unique_ptr<PreparedShapes> prepareShapes(const std::vector<ShapeRequest> &requests);
  void adoptShapes(PreparedShapes &prepared); // waits for the work if it is not done
  size_t shapeBuildCount() const;             // shapes built when their body was, not found ready
  size_t sharedShapeCount() const;            // model shapes kept now
  uint32_t withoutRagdolls() const;           // a QueryOptions::layerMask of every layer but the ragdolls'
  // Removes every body and character; they are created again from the components on the next update. For when the
  // entities were replaced wholesale (the editor's Stop).
  void reset();

  glm::vec3 getGravity() const;
  void setGravity(const glm::vec3 &gravity);

  // Dynamic bodies (no effect on others, or before the body exists: at the latest one update after the component). A
  // NaN or infinite value is ignored, with a warning in the log: one per entity and kind of value.
  glm::vec3 getLinearVelocity(Entity entity) const;
  void setLinearVelocity(Entity entity, const glm::vec3 &velocity);
  glm::vec3 getAngularVelocity(Entity entity) const;
  void setAngularVelocity(Entity entity, const glm::vec3 &velocity);
  // A character (CharacterController) stops: its fall or jump speed is dropped (GameEntity::teleport); nothing for
  // others
  void stopCharacter(Entity entity);
  // It leaves whatever it was on at that vertical speed, in the air or not (a leap off a ladder); its `move` is the
  // rest
  void launchCharacter(Entity entity, float speed);
  // Forces and torques act for the frame they are asked for in: called every frame, they push the same at any rate
  void addImpulse(Entity entity, const glm::vec3 &impulse);        // kg * units/s, at the center of mass
  void addForce(Entity entity, const glm::vec3 &force);            // for this frame
  void addTorque(Entity entity, const glm::vec3 &torque);          // N * m, for this frame
  void addAngularImpulse(Entity entity, const glm::vec3 &impulse); // N * m * s, at once
  void addImpulseAt(Entity entity, const glm::vec3 &impulse, const glm::vec3 &worldPoint); // off the center: spins too
  void addForceAt(Entity entity, const glm::vec3 &force, const glm::vec3 &worldPoint); // for this frame, off the center

  // The nearest body along a ray; `accept` skips entities it returns false for, and only bodies on the layers in
  // `layerMask` (bit n: layer n, see CollisionLayers::maskOf) are hit. Characters are not hit: see QueryOptions.
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const std::function<bool(Entity)> &accept = nullptr,
                                uint32_t layerMask = CollisionLayers::kAllLayers) const;
  // The same with options: layers, entities to ignore, and `characters` to let the ray hit character controllers
  // (their kinematic inner body, reported as the character's entity), which it passes through by default
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const QueryOptions &options) const;

  // `count` of the same, close together, along one direction, into `hits`: cheaper, and the threads of a worker pool
  // may call it at once without waiting for each other. Only while nothing changes the bodies.
  void raycastGroup(const glm::vec3 *origins, size_t count, const glm::vec3 &direction, float maxDistance,
                    const QueryOptions &options, std::optional<RayHit> *hits) const;

  // The entities whose bodies overlap a sphere or a box (`rotation` in degrees, as a Transform's), each once; sensors
  // count. The options are the raycast's: layers, entities to ignore, and characters (left out by default).
  std::vector<Entity> overlapSphere(const glm::vec3 &center, float radius, const QueryOptions &options = {}) const;
  std::vector<Entity> overlapBox(const glm::vec3 &center, const glm::vec3 &halfExtents,
                                 const glm::vec3 &rotation = glm::vec3(0.0f), const QueryOptions &options = {}) const;
  // Sweeps a capsule (segment `fromStart..fromTip` at the start of the step to `toStart..toTip` at the end, `radius`
  // thick) across both translation and rotation, returning each hit entity once (earliest hit first) with its contact
  // point and surface normal.
  std::vector<RayHit> sweepCapsule(const glm::vec3 &fromStart, const glm::vec3 &fromTip, const glm::vec3 &toStart,
                                   const glm::vec3 &toTip, float radius, const QueryOptions &options = {}) const;

  // Whether an upright capsule standing on `base` (its lowest point), `height` tall in all and `radius` wide,
  // overlaps a static or kinematic body (dynamic bodies and sensors are not obstacles: they move or do not block)
  bool isCapsuleBlocked(const glm::vec3 &base, float height, float radius) const;
  // The triangles, in world space, of the static and kinematic bodies that are not sensors (characters' own bodies
  // left out) in the box between `min` and `max`: three indices into `vertices` per triangle, counter-clockwise seen
  // from outside the body (an upward face has an upward normal, whatever the body's rotation or the sign of its scale).
  // Only a coarse cut is made: some triangles lie partly or wholly outside the box. Appended to the vectors.
  void collectTriangles(const glm::vec3 &min, const glm::vec3 &max, std::vector<glm::vec3> &vertices,
                        std::vector<int> &indices) const;
  // The box around every static body that is not a sensor; false when there are none
  bool getStaticBounds(glm::vec3 &min, glm::vec3 &max) const;

  // Bodies that started touching during the last update (sensors included), each pair once however many parts of their
  // shapes touch
  const std::vector<PhysicsContact> &getContacts() const;
  // Pairs that stopped touching during the last update (sensors included), each pair once, when their last part let go.
  // A pair that touched and separated within one update is in both lists. A body destroyed (or rebuilt, by changing its
  // RigidBody or scale) while touching ends its contacts without an entry here: only entities that still have their
  // body are listed.
  const std::vector<PhysicsContactEnd> &getContactEnds() const;

  size_t getBodyCount() const;
  // Every body Jolt holds, those of ragdolls included (for telling that something leaked)
  size_t getTotalBodyCount() const;

  // A character controller that is off has no body in the world and is not moved (the entity keeps its Transform); on
  // again it is made at the Transform it has then, standing nowhere yet (not on the ground until the next update).
  // Used while a ragdoll has the character.
  void setCharacterEnabled(Entity entity, bool enabled);
  bool isCharacterEnabled(Entity entity) const;
  // A character that is carried goes where its Transform is put and nowhere else: no gravity, no `move`, nothing stops
  // it. Its body stays in the world (blows and rays that found it still do). Used while one crosses a NavLink.
  // With `walking`, the velocity it is carried at, it is told as on the ground and moving so; else as in the air,
  // still.
  void setCharacterCarried(Entity entity, bool carried, const std::optional<glm::vec3> &walking = std::nullopt);

  // A character that is kept beside another entity (a PairSystem's): in every step it goes to that one's place plus
  // `away`, as its `move` would take it, so walls and steps still count; `within` is the seconds it takes to get there.
  // `raised`: up in the air too, with no gravity until it is let go. It goes on from there at `rise`, how fast its
  // place was going up, or falls from rest when something kept it from its place. Nothing: it is let go.
  struct CharacterFollow {
    Entity leader = -1;
    glm::vec3 away{0.0f}; // world space; y counts only when raised
    float within = 0.0f;
    bool raised = false;
    float rise = 0.0f;
  };
  void setCharacterFollow(Entity entity, const std::optional<CharacterFollow> &follow);
  // Two that stand in each other's place: their characters move through one another
  void setCompanions(Entity a, Entity b, bool companions);

  // ---- Ragdolls ----
  // Bodies that are not components: a jointed set of capsules for one entity (the character that falls limp), made and
  // removed by the RagdollSystem. They are dynamic, on the "ragdoll" collision layer, never collide with each other,
  // and are not reported as contacts; a ray or an overlap that hits one reports the owner entity.
  struct RagdollBody {
    glm::vec3 position{0.0f};                        // the body's frame in the world (a bone's origin)...
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};      // ...and orientation
    glm::vec3 shapeCenter{0.0f};                     // the capsule's middle, in the body's frame
    glm::quat shapeRotation{1.0f, 0.0f, 0.0f, 0.0f}; // turns the capsule's long (Y) axis along the bone
    float halfHeight = 0.1f;                         // of the capsule's straight part
    float radius = 0.05f;
    float mass = 1.0f;
    int parent = -1; // the index of the body it hangs from (always before it); -1 for the root
    enum class Joint { SwingTwist, Hinge } joint = Joint::SwingTwist;
    glm::vec3 pivot{0.0f};            // the joint's place, in the world
    glm::vec3 axis{0.0f, 1.0f, 0.0f}; // the twist axis of a SwingTwist, the turning axis of a Hinge (world)
    // Degrees. SwingTwist: the cone's half-angles about the two axes across `axis`, and the twist range. Hinge: the
    // range (twistMin <= 0 <= twistMax), from the pose it is made in.
    float swingNormal = 45.0f, swingPlane = 45.0f, twistMin = -30.0f, twistMax = 30.0f;
  };
  // Returns an id (> 0), or 0 when it could not be made. Every body moves at `velocity` to start with.
  int createRagdoll(Entity owner, const std::vector<RagdollBody> &bodies, const glm::vec3 &velocity);
  void destroyRagdoll(int id);
  // Each body's frame in the world now (position and rotation, no scale); false for an id that is not a ragdoll
  bool ragdollFrames(int id, std::vector<glm::mat4> &frames) const;
  std::vector<glm::vec3> ragdollVelocities(int id) const;
  // A push of `impulse` (kg * units/s) in all: half at `point` on the nearest body, the rest shared out by mass
  void ragdollImpulse(int id, const glm::vec3 &impulse, const glm::vec3 &point);
  // How far, in degrees, the worst joint is outside its limits now (0: all within)
  float ragdollLimitExcess(int id) const;
  // How deep, in world units, the worst two of its pieces that collide with each other are inside one another now
  float ragdollSelfOverlap(int id) const;
  // The bodies' frames and velocities are finite and none is out in the distance (a ragdoll that blew up is not)
  bool ragdollSane(int id, float maxDistance) const;

  // Joints (see Joint): whether the entity's constraint exists now (not while its target is missing or has no body),
  // a hinge's current angle in degrees from the pose it was built in (-180 to 180) and a slider's current position in
  // units from it. 0 without a built joint of that type.
  bool isJointBuilt(Entity entity) const;
  // Whether the entity's joint broke (it stays apart until the Joint changes or is set again)
  bool isJointBroken(Entity entity) const;
  // The joints that broke during the last update
  const std::vector<PhysicsJointBreak> &getJointBreaks() const;
  // Lets a broken joint be built again as it is (GameEntity::setJoint with the same values)
  void forgetJointBreak(Entity entity);
  float getJointAngle(Entity entity) const;
  float getJointPosition(Entity entity) const;

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
