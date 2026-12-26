// Jolt-backed physics: bodies and characters kept in step with the ECS.

#include "systems/physics/physicsSystem.h"
#include "foundation/guarded.h"

#include "components/characterController.h"
#include "components/joint.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "foundation/collisionLayers.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

// Jolt.h comes before any other Jolt header
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/StaticArray.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace {
constexpr float kStep = 1.0f / 60.0f;
// Set in the user data of a ragdoll's bodies (the entity number stays in the low bits, which is all a cast to Entity
// reads)
constexpr JPH::uint64 kRagdollMark = 1ull << 62;

// The closest distance between segments p0-p1 and q0-q1
float segmentDistance(const glm::vec3 &p0, const glm::vec3 &p1, const glm::vec3 &q0, const glm::vec3 &q1) {
  const glm::vec3 d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
  const float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
  float s = 0.0f, t = 0.0f;
  if (a <= 1e-8f && e <= 1e-8f)
    return glm::length(r);
  if (a <= 1e-8f) {
    t = std::clamp(f / e, 0.0f, 1.0f);
  } else {
    const float c = glm::dot(d1, r);
    if (e <= 1e-8f) {
      s = std::clamp(-c / a, 0.0f, 1.0f);
    } else {
      const float b = glm::dot(d1, d2), denom = a * e - b * b;
      s = denom > 1e-8f ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
      t = (b * s + f) / e;
      if (t < 0.0f) {
        t = 0.0f;
        s = std::clamp(-c / a, 0.0f, 1.0f);
      } else if (t > 1.0f) {
        t = 1.0f;
        s = std::clamp((b - c) / a, 0.0f, 1.0f);
      }
    }
  }
  return glm::length((p0 + d1 * s) - (q0 + d2 * t));
}

// A ragdoll piece's capsule as a segment in the world (its radius around it)
void ragdollSegment(const PhysicsSystem::RagdollBody &body, glm::vec3 &from, glm::vec3 &to) {
  const glm::vec3 center = body.position + body.rotation * body.shapeCenter;
  const glm::vec3 axis = body.rotation * body.shapeRotation * glm::vec3(0.0f, 1.0f, 0.0f);
  const float half = std::max(body.halfHeight, 0.005f); // as the capsule is made
  from = center - axis * half;
  to = center + axis * half;
}
constexpr int kMaxStepsPerUpdate = 4; // after a long hitch, slow down rather than spiral

// Jolt's object layers are a collision layer (CollisionLayers) times two: the low bit says whether the body moves. The
// broadphase keeps only that split, so what never moves is not tested against itself however many layers there are,
// and the matrix is checked per pair of object layers.
namespace Layers {
constexpr JPH::ObjectLayer objectLayer(int layer, bool moving) {
  return static_cast<JPH::ObjectLayer>(layer * 2 + (moving ? 1 : 0));
}
constexpr bool isMoving(JPH::ObjectLayer layer) { return (layer & 1) != 0; }
constexpr int collisionLayer(JPH::ObjectLayer layer) { return layer >> 1; }
} // namespace Layers
namespace BroadPhaseLayers {
constexpr JPH::BroadPhaseLayer NonMoving(0);
constexpr JPH::BroadPhaseLayer Moving(1);
constexpr unsigned Count = 2;
} // namespace BroadPhaseLayers

class ObjectLayerPairs final : public JPH::ObjectLayerPairFilter {
public:
  explicit ObjectLayerPairs(const CollisionLayers &layers) : m_layers(layers) {}
  bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
    return (Layers::isMoving(a) || Layers::isMoving(b)) &&
           m_layers.collide(Layers::collisionLayer(a), Layers::collisionLayer(b));
  }

private:
  const CollisionLayers &m_layers;
};

class BroadPhaseLayerMap final : public JPH::BroadPhaseLayerInterface {
public:
  unsigned GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }
  JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
    return Layers::isMoving(layer) ? BroadPhaseLayers::Moving : BroadPhaseLayers::NonMoving;
  }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
    return layer == BroadPhaseLayers::NonMoving ? "NonMoving" : "Moving";
  }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
  bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override {
    return Layers::isMoving(layer) || broadPhaseLayer == BroadPhaseLayers::Moving;
  }
};

// Lets a query see only the collision layers in a mask
class LayerMaskFilter final : public JPH::ObjectLayerFilter {
public:
  explicit LayerMaskFilter(uint32_t mask) : m_mask(mask) {}
  bool ShouldCollide(JPH::ObjectLayer layer) const override {
    return ((m_mask >> Layers::collisionLayer(layer)) & 1u) != 0;
  }

private:
  uint32_t m_mask;
};

// Collects the contacts that began and ended; Jolt calls it from its worker threads. Jolt reports a contact per pair of
// sub-shapes (a box on a mesh touches many triangles), so the touching sub-shapes of each pair of bodies are counted:
// the pair begins with the first and ends with the last. OnContactRemoved gives only body IDs, and the bodies may be
// gone by then (it cannot lock them), so what the pair needs to be reported is kept from when it began.
//
// Jolt also drops the contacts of bodies that fall asleep, though they still rest on each other: those pairs are kept
// as dormant instead of ending, and begin again silently when Jolt reports the contact again (something woke them).
// A dormant pair with a body that is awake and no contact back is a pair that really separated (a body lifted away
// while asleep), and ends.
class ContactCollector final : public JPH::ContactListener {
public:
  struct Pair {
    int count = 0; // touching sub-shapes
    Entity a = 0, b = 0;
    JPH::BodyID idA, idB;
    int awakeUpdates = 0; // dormant pairs: updates with a body awake and no contact back
  };

  // Two bodies joined by a Joint with collideConnected off do not collide with each other: Jolt asks here before it
  // makes a contact (a group filter would do the same, but needs every body built with one and a filter class of its
  // own, for a rule that touches a few bodies). The pairs change on the main thread between steps, when Jolt's workers
  // are idle, so reading them needs no lock; most scenes have none, which is a single empty() check per candidate pair.
  JPH::ValidateResult OnContactValidate(const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg,
                                        const JPH::CollideShapeResult &) override {
    // Two pieces of one ragdoll: their group filter already let only the pairs that may touch through (see
    // createRagdoll)
    if ((a.GetUserData() & b.GetUserData() & kRagdollMark) != 0 &&
        static_cast<Entity>(a.GetUserData()) == static_cast<Entity>(b.GetUserData()))
      return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    if (!ignored.empty() &&
        ignored.count(entityKey(static_cast<Entity>(a.GetUserData()), static_cast<Entity>(b.GetUserData()))) > 0)
      return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
    return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
  }
  void ignorePair(Entity a, Entity b) { ++ignored[entityKey(a, b)]; }
  void allowPair(Entity a, Entity b) {
    const auto it = ignored.find(entityKey(a, b));
    if (it != ignored.end() && --it->second <= 0)
      ignored.erase(it);
  }

  void OnContactAdded(const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &manifold,
                      JPH::ContactSettings &) override {
    if (((a.GetUserData() | b.GetUserData()) & kRagdollMark) != 0)
      return; // a ragdoll's pieces touching things are not events of the entity they belong to
    const JPH::RVec3 point = manifold.GetWorldSpaceContactPointOn1(0);
    const JPH::Vec3 normal = manifold.mWorldSpaceNormal;
    const uint64_t key = keyOf(a.GetID(), b.GetID());
    std::lock_guard<std::mutex> lock(mutex);
    Pair &pair = pairs[key];
    if (pair.count++ > 0)
      return; // these bodies already touch somewhere else
    pair.a = static_cast<Entity>(a.GetUserData());
    pair.b = static_cast<Entity>(b.GetUserData());
    pair.idA = a.GetID();
    pair.idB = b.GetID();
    if (dormant.erase(key) > 0)
      return; // they were only asleep, not new
    contacts.push_back({pair.a, pair.b, glm::vec3(point.GetX(), point.GetY(), point.GetZ()),
                        glm::vec3(normal.GetX(), normal.GetY(), normal.GetZ())});
  }

  void OnContactRemoved(const JPH::SubShapeIDPair &subShapes) override {
    const uint64_t key = keyOf(subShapes.GetBody1ID(), subShapes.GetBody2ID());
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = pairs.find(key);
    if (it == pairs.end() || --it->second.count > 0)
      return;
    ended.push_back({key, it->second});
    pairs.erase(it);
  }

  // After an update, on the main thread: hands over the contacts that began and the pairs that stopped touching.
  // `owns` says whether an entity still has that very body; a pair of bodies that no longer exist is not reported (the
  // entity number may already belong to another entity). `stepped` is whether the simulation advanced.
  void collect(const JPH::BodyInterface &bodyInterface, bool stepped,
               const std::function<bool(Entity, JPH::BodyID)> &owns, std::vector<PhysicsContact> &began,
               std::vector<PhysicsContactEnd> &ends) {
    std::lock_guard<std::mutex> lock(mutex);
    began.swap(contacts);
    contacts.clear();
    auto asleep = [&](const Pair &pair) {
      return !bodyInterface.IsActive(pair.idA) && !bodyInterface.IsActive(pair.idB);
    };
    for (const Ended &end : ended) {
      if (!owns(end.pair.a, end.pair.idA) || !owns(end.pair.b, end.pair.idB))
        continue;
      if (asleep(end.pair))
        dormant[end.key] = end.pair;
      else
        ends.push_back({end.pair.a, end.pair.b});
    }
    ended.clear();
    if (!stepped)
      return;
    for (auto it = dormant.begin(); it != dormant.end();) {
      Pair &pair = it->second;
      if (!owns(pair.a, pair.idA) || !owns(pair.b, pair.idB)) {
        it = dormant.erase(it);
      } else if (!asleep(pair) && ++pair.awakeUpdates >= 2) { // a step may wake it before its contact is found again
        ends.push_back({pair.a, pair.b});
        it = dormant.erase(it);
      } else {
        if (asleep(pair))
          pair.awakeUpdates = 0;
        ++it;
      }
    }
  }

  // Forgets everything (the bodies were all removed)
  void clear() {
    std::lock_guard<std::mutex> lock(mutex);
    pairs.clear();
    dormant.clear();
    contacts.clear();
    ended.clear();
  }

private:
  struct Ended {
    uint64_t key;
    Pair pair;
  };
  // The pair of bodies, the same whichever order Jolt names them in
  static uint64_t keyOf(JPH::BodyID a, JPH::BodyID b) {
    const uint32_t first = std::min(a.GetIndexAndSequenceNumber(), b.GetIndexAndSequenceNumber());
    const uint32_t second = std::max(a.GetIndexAndSequenceNumber(), b.GetIndexAndSequenceNumber());
    return (static_cast<uint64_t>(first) << 32) | second;
  }

  static uint64_t entityKey(Entity a, Entity b) {
    const uint32_t first = static_cast<uint32_t>(std::min(a, b));
    const uint32_t second = static_cast<uint32_t>(std::max(a, b));
    return (static_cast<uint64_t>(first) << 32) | second;
  }

  std::unordered_map<uint64_t, int> ignored; // pairs of entities that do not collide, counted per joint
  std::mutex mutex;
  std::vector<PhysicsContact> contacts;
  std::vector<Ended> ended;
  std::unordered_map<uint64_t, Pair> pairs;   // touching, in Jolt's contact list
  std::unordered_map<uint64_t, Pair> dormant; // touching, asleep: not in Jolt's list
};

// Skips what a query's options leave out; the character controllers' inner bodies unless `characters` is set
class QueryFilter final : public JPH::BodyFilter {
public:
  QueryFilter(const QueryOptions &options, const std::function<bool(const JPH::Body &)> &isCharacter)
      : m_options(options), m_isCharacter(isCharacter) {}
  bool ShouldCollideLocked(const JPH::Body &body) const override {
    if (!m_options.characters && m_isCharacter(body))
      return false;
    return m_options.accepts(static_cast<Entity>(body.GetUserData()));
  }

private:
  const QueryOptions &m_options;
  const std::function<bool(const JPH::Body &)> &m_isCharacter;
};

JPH::Vec3 toJolt(const glm::vec3 &v) { return JPH::Vec3(v.x, v.y, v.z); }
glm::vec3 toGlm(const JPH::Vec3 &v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
JPH::Quat toJolt(const glm::quat &q) { return JPH::Quat(q.x, q.y, q.z, q.w); }
bool isFinite(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
glm::quat toGlm(const JPH::Quat &q) { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

// The same order as TransformSystem::calculateModelMatrix: Y, then X, then Z
glm::quat rotationOf(const glm::vec3 &degrees) {
  const glm::vec3 radians = glm::radians(degrees);
  return glm::angleAxis(radians.y, glm::vec3(0, 1, 0)) * glm::angleAxis(radians.x, glm::vec3(1, 0, 0)) *
         glm::angleAxis(radians.z, glm::vec3(0, 0, 1));
}
glm::quat rotationOf(const Transform &transform) { return rotationOf(transform.rotation); }

void trace(const char *format, ...) {
  char message[1024];
  va_list arguments;
  va_start(arguments, format);
  std::vsnprintf(message, sizeof(message), format, arguments);
  va_end(arguments);
  LOG_I("[Jolt] %s", message);
}

#ifdef JPH_ENABLE_ASSERTS
bool assertFailed(const char *expression, const char *message, const char *file, unsigned line) {
  LOG_E("[Jolt] %s:%u: (%s) %s", file, line, expression, message ? message : "");
  return false; // carry on rather than break into a debugger
}
#endif

// Jolt's process-wide setup, done once however many engines come and go
void initializeJolt() {
  static bool done = [] {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = trace;
    JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = assertFailed;)
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    return true;
  }();
  (void)done;
}
} // namespace

// ---- Shapes made from a model's triangles ----

namespace {
// What such a shape is built from. The scale is part of it: hulls are built at their size rather than scaled after
struct ShapeKey {
  uint64_t collision; // Mesh::collisionId
  BodyShape shape;    // ConvexHull or Mesh
  glm::vec3 scale;
  bool operator==(const ShapeKey &other) const {
    return collision == other.collision && shape == other.shape && scale == other.scale;
  }
};
struct ShapeKeyHash {
  size_t operator()(const ShapeKey &key) const {
    size_t hash = std::hash<uint64_t>()(key.collision * 2 + (key.shape == BodyShape::Mesh ? 1 : 0));
    for (int i = 0; i < 3; ++i)
      hash = hash * 1099511628211ull ^ std::hash<float>()(key.scale[i]);
    return hash;
  }
};

// Runs on any thread
JPH::ShapeSettings::ShapeResult buildModelShape(BodyShape shape, const std::vector<glm::vec3> &positions,
                                                const std::vector<uint32_t> &indices, const glm::vec3 &scale) {
  if (shape == BodyShape::ConvexHull) {
    JPH::Array<JPH::Vec3> points;
    points.reserve(positions.size());
    for (const glm::vec3 &vertex : positions)
      points.push_back(toJolt(vertex * scale));
    return JPH::ConvexHullShapeSettings(points).Create();
  }
  JPH::VertexList vertices;
  vertices.reserve(positions.size());
  for (const glm::vec3 &vertex : positions)
    vertices.push_back(JPH::Float3(vertex.x * scale.x, vertex.y * scale.y, vertex.z * scale.z));
  JPH::IndexedTriangleList triangles;
  triangles.reserve(indices.size() / 3);
  // A mirroring scale (an odd number of negative axes) turns the triangles inside out: the winding is kept
  // counter-clockwise seen from outside, which collision does not need but the navigation mesh does
  const bool mirrored = scale.x * scale.y * scale.z < 0.0f;
  for (size_t i = 0; i + 2 < indices.size(); i += 3)
    triangles.push_back(mirrored ? JPH::IndexedTriangle(indices[i], indices[i + 2], indices[i + 1])
                                 : JPH::IndexedTriangle(indices[i], indices[i + 1], indices[i + 2]));
  return JPH::MeshShapeSettings(vertices, triangles).Create();
}
} // namespace

struct PhysicsSystem::PreparedShapes::Work {
  // A copy: the mesh is the main thread's, which may drop it meanwhile
  struct Geometry {
    std::vector<glm::vec3> vertices;
    std::vector<uint32_t> indices;
  };
  struct Item {
    ShapeKey key;
    std::shared_ptr<const Geometry> geometry;
    JPH::ShapeRefC shape; // null: it could not be built (the body says so when it is)
  };
  std::vector<Item> items;
  std::atomic<size_t> next{0};
  std::atomic<bool> cancelled{false};
};

PhysicsSystem::PreparedShapes::PreparedShapes() : m_work(std::make_shared<Work>()) {}
PhysicsSystem::PreparedShapes::~PreparedShapes() { m_work->cancelled = true; } // (the futures wait for the threads)
bool PhysicsSystem::PreparedShapes::ready() const {
  return std::all_of(m_threads.begin(), m_threads.end(), [](const std::future<void> &thread) {
    return !thread.valid() || thread.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
  });
}

struct PhysicsSystem::Impl {
  ComponentManager &componentManager;
  ResourceSystem &resourceSystem;
  TransformSystem &transformSystem;

  const CollisionLayers &layers;
  uint32_t layersVersion;
  ObjectLayerPairs objectLayerPairs;
  BroadPhaseLayerMap broadPhaseLayers;
  ObjectVsBroadPhase objectVsBroadPhase;
  ContactCollector contactCollector;
  std::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> tempAllocator;
  std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
  std::unique_ptr<JPH::PhysicsSystem> system;

  // What each entity's body was built from, to rebuild it when that changes, and its last written Transform, to
  // tell a move by game code or the editor (handed to the body) from the simulation's own
  // The simulated pose at the last step and the one before it, for interpolate(). The Transform may show something
  // between them (that is `written`); the simulation's own is `current`.
  struct Pose {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool operator==(const Pose &other) const { return position == other.position && rotation == other.rotation; }
  };
  struct Motion {
    Pose previous, current;
    bool settled = true; // the Transform shows `current`, and nothing moved it since
    void jump(const Pose &pose) {
      previous = current = pose;
      settled = true;
    }
    void advance(const Pose &pose) {
      previous = current;
      current = pose;
      settled = previous == current;
    }
  };

  struct BodyRecord {
    JPH::BodyID id;
    RigidBody settings;
    glm::vec3 scale;
    uint32_t meshHandle;
    Transform written;
    // A static body that game code keeps moving (see warnIfStaticMoves)
    uint64_t lastMovedStep = 0;
    int movedSteps = 0;
    bool warnedMoving = false;
    Motion motion; // dynamic bodies only
  };
  std::unordered_map<Entity, BodyRecord> bodies;

  // The ground of a Terrain, and what it was built from
  struct TerrainRecord {
    JPH::BodyID id;
    uint64_t edit = 0;
    float size = 0.0f, height = 0.0f;
    glm::vec3 position{0.0f};
  };
  std::unordered_map<Entity, TerrainRecord> terrains;

  void removeTerrain(const TerrainRecord &record) {
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    bodyInterface.RemoveBody(record.id);
    bodyInterface.DestroyBody(record.id);
  }

  void syncTerrains() {
    for (auto it = terrains.begin(); it != terrains.end();) {
      const Terrain *terrain = componentManager.tryGet<Terrain>(it->first);
      if (terrain && terrain->data && componentManager.has<Transform>(it->first)) {
        ++it;
        continue;
      }
      removeTerrain(it->second);
      it = terrains.erase(it);
    }
    componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &terrain) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!terrain.data || !transform || !(terrain.size > 0.0f))
        return;
      const TerrainData &data = *terrain.data;
      auto found = terrains.find(entity);
      if (found != terrains.end()) {
        TerrainRecord &record = found->second;
        // While the brush is at work, the ground it leaves is made solid once, when it is done
        const bool changed = record.edit != data.edit || record.size != terrain.size || record.height != terrain.height;
        if (!changed || data.busy) {
          if (record.position != transform->position) {
            record.position = transform->position;
            system->GetBodyInterface().SetPosition(record.id, JPH::RVec3(toJolt(transform->position)),
                                                   JPH::EActivation::DontActivate);
          }
          return;
        }
        removeTerrain(record);
        terrains.erase(found);
      }
      TerrainRecord record{{}, data.edit, terrain.size, terrain.height, transform->position};
      const float spacing = terrain.spacing();
      JPH::HeightFieldShapeSettings settings;
      settings.mOffset = JPH::Vec3(-terrain.size * 0.5f, 0.0f, -terrain.size * 0.5f);
      settings.mScale = JPH::Vec3(spacing, 1.0f, spacing);
      settings.mSampleCount = static_cast<JPH::uint32>(data.samples);
      settings.mBlockSize = 4;
      settings.mBitsPerSample = 12;
      settings.mHeightSamples.reserve(data.heights.size());
      for (uint16_t value : data.heights)
        settings.mHeightSamples.push_back((static_cast<float>(value) - TerrainData::kFlat) / 65535.0f * terrain.height);
      const JPH::ShapeSettings::ShapeResult shape = settings.Create();
      if (shape.HasError()) {
        LOG_W("[Physics] Entity %d: could not build its terrain (%s)", entity, shape.GetError().c_str());
        return;
      }
      JPH::BodyCreationSettings body(shape.Get(), JPH::RVec3(toJolt(transform->position)), JPH::Quat::sIdentity(),
                                     JPH::EMotionType::Static,
                                     Layers::objectLayer(layers.resolve(RigidBody().layer), false));
      body.mUserData = static_cast<JPH::uint64>(entity);
      body.mFriction = RigidBody().friction;
      record.id = system->GetBodyInterface().CreateAndAddBody(body, JPH::EActivation::DontActivate);
      if (record.id.IsInvalid())
        return;
      terrains[entity] = record;
      // What slept on the old ground looks for the new one
      for (const auto &[other, each] : bodies)
        if (each.settings.type == BodyType::Dynamic)
          system->GetBodyInterface().ActivateBody(each.id);
    });
  }

  // Whether the physics can take what game code asked for: one NaN would spread to every body it touches. What it
  // cannot is ignored, and said once per entity and kind (`what`, a literal): a script may well ask for it every frame.
  bool usable(Entity entity, const char *what, const glm::vec3 &value) {
    if (isFinite(value))
      return true;
    if (refused[entity].insert(what).second) {
      const Name *name = componentManager.tryGet<Name>(entity);
      LOG_W("[Physics] Ignored a %s that is not finite (%g, %g, %g) on '%s' (entity %d)", what, value.x, value.y,
            value.z, name ? name->name.c_str() : "", entity);
    }
    return false;
  }
  std::unordered_map<Entity, std::unordered_set<std::string>> refused; // what `usable` has already warned about

  // Velocity and impulse set on an entity whose body Jolt does not have yet (created this frame): applied when
  // sync builds it. Empty almost always, so it costs nothing per frame.
  struct PendingMotion {
    std::optional<glm::vec3> linear, angular;
    glm::vec3 impulse{0.0f}, angularImpulse{0.0f};
    // Pushes off the center: (vector, world point), applied in order
    std::vector<std::pair<glm::vec3, glm::vec3>> impulsesAt;
  };
  std::unordered_map<Entity, PendingMotion> pending;

  // Forces act for the length of the frame they are asked for in, while the simulation advances in steps of its own:
  // each is kept as what it gives in that time (force x seconds), shared out among the steps of the frame or, when it
  // has none, left for the next one. So a force asked for every frame pushes as hard at any frame rate.
  struct Force {
    enum class Kind { Center, AtPoint, Torque };
    Entity entity;
    Kind kind;
    glm::vec3 amount;
    glm::vec3 offset{0.0f}; // AtPoint: from the body's position, which may move before the step
  };
  std::vector<Force> frameForces; // asked for since the last update, in newtons
  std::vector<Force> stepForces;  // waiting for a step, times the seconds they last

  void addForce(Entity entity, Force::Kind kind, const glm::vec3 &amount, const glm::vec3 &offset = glm::vec3(0.0f)) {
    if (dynamicBody(entity) || pendingFor(entity))
      frameForces.push_back({entity, kind, amount, offset});
  }

  // Before each of the frame's steps
  void applyForces(int steps) {
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    const float share = 1.0f / (static_cast<float>(steps) * kStep);
    for (const Force &force : stepForces) {
      const BodyRecord *record = dynamicBody(force.entity);
      if (!record)
        continue; // gone, or no longer dynamic
      const JPH::Vec3 amount = toJolt(force.amount * share);
      if (force.kind == Force::Kind::Torque)
        bodyInterface.AddTorque(record->id, amount);
      else if (force.kind == Force::Kind::AtPoint)
        bodyInterface.AddForce(record->id, amount, bodyInterface.GetPosition(record->id) + toJolt(force.offset));
      else
        bodyInterface.AddForce(record->id, amount);
    }
  }

  // Where a world point is from the body, as game code sees it: from its Transform, which may show the body a little
  // behind the simulation (see interpolate)
  glm::vec3 offsetOf(Entity entity, const glm::vec3 &worldPoint) const {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    return transform ? worldPoint - transform->position : glm::vec3(0.0f);
  }

  // The entity's pending motion, if it is a dynamic body that sync has yet to build
  PendingMotion *pendingFor(Entity entity) {
    if (bodies.count(entity))
      return nullptr;
    const RigidBody *body = componentManager.tryGet<RigidBody>(entity);
    if (!body || body->type != BodyType::Dynamic || componentManager.has<CharacterController>(entity))
      return nullptr;
    return &pending[entity];
  }

  // A joint's constraint, and what it was built from. The record exists for every Joint component, built or not: a
  // joint waits for its target by name (resolved like a CameraRig's) and for both bodies.
  struct JointRecord {
    Joint built;                                 // the component as the constraint was built or last updated from it
    JPH::Ref<JPH::TwoBodyConstraint> constraint; // null until built
    Entity connected = -1;                       // the entity whose body is the other end (-1: the world), once built
    bool pairIgnored = false;                    // collideConnected is off: the pair is in the contact collector
    Entity resolved = -1;                        // what `target` named when last looked up
    std::string resolvedName;
    uint64_t nextLookup = 0; // jointTicks at which a name that was not found is looked up again
    bool warned = false;     // the reason it is not built was logged
    bool broken = false;     // past its break force or torque: not built again until the Joint changes (`built`)
  };
  std::vector<PhysicsJointBreak> jointBreaks; // during the last update
  std::unordered_map<Entity, JointRecord> joints;
  uint64_t jointTicks = 0; // syncs so far, for the lookup retry

  struct CharacterRecord {
    JPH::Ref<JPH::CharacterVirtual> character;
    CharacterController settings;       // the shape part, to rebuild it
    float radius = 0.0f, height = 0.0f; // the capsule built, scaled (characterCapsule)
    Transform written;
    std::string layerName; // what layerIndex was resolved from, and when
    uint32_t layerVersion = 0;
    int layerIndex = 0;
    Motion motion;
    std::optional<float> launch; // (see launchCharacter)
  };
  std::unordered_map<Entity, CharacterRecord> characters;
  bool interpolation = false;
  std::unordered_set<Entity> disabledCharacters; // controllers that are off (see setCharacterEnabled)
  std::unordered_map<Entity, std::optional<glm::vec3>> carriedCharacters; // (see setCharacterCarried)
  std::unordered_map<Entity, CharacterFollow> following;                  // (see setCharacterFollow)
  std::unordered_map<Entity, Entity> companions;                          // both ways round (see setCompanions)

  struct RagdollRecord {
    Entity owner = -1;
    std::vector<JPH::BodyID> ids;
    std::vector<JPH::Ref<JPH::TwoBodyConstraint>> constraints; // per body; null for the root
    std::vector<RagdollBody> specs;
    std::vector<std::pair<float, float>> hingeLimits; // radians, as the constraint was made
    std::vector<bool>
        apart; // pairs (i * count + j) that do not collide: joined, siblings, or deep in each other at the start
  };
  std::unordered_map<int, RagdollRecord> ragdolls;
  int nextRagdoll = 1;

  std::vector<PhysicsContact> contacts;       // from the last update
  std::vector<PhysicsContactEnd> contactEnds; // from the last update
  float accumulator = 0.0f;
  uint64_t step = 0;       // simulation steps so far
  bool simulating = false; // sync is running inside a step, not for a paused or edited scene

  Impl(ComponentManager &cm, ResourceSystem &rs, TransformSystem &ts, const CollisionLayers &collisionLayers)
      : componentManager(cm), resourceSystem(rs), transformSystem(ts), layers(collisionLayers),
        layersVersion(collisionLayers.version()), objectLayerPairs(collisionLayers) {
    initializeJolt();
    // Past the 16 MB (a crowd of ragdolls, many contacts) it falls back to malloc instead of aborting
    tempAllocator = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(16 * 1024 * 1024);
    const int threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    jobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
    system = std::make_unique<JPH::PhysicsSystem>();
    system->Init(65536, 0, 65536, 20480, broadPhaseLayers, objectVsBroadPhase, objectLayerPairs);
    system->SetContactListener(&contactCollector);
  }

  ~Impl() {
    removeAll();
    system.reset();
  }

  // A character's inner body (see createCharacter)
  bool isCharacter(const JPH::Body &body) const {
    const auto it = characters.find(static_cast<Entity>(body.GetUserData()));
    return it != characters.end() && it->second.character->GetInnerBodyID() == body.GetID();
  }

  // The entities whose bodies overlap a shape at a place, each once (an entity with several parts is one)
  std::vector<Entity> overlapping(const JPH::Shape &shape, const glm::vec3 &center, const glm::quat &rotation,
                                  const QueryOptions &options) const {
    const std::function<bool(const JPH::Body &)> isCharacterBody = [this](const JPH::Body &body) {
      return isCharacter(body);
    };
    const QueryFilter filter(options, isCharacterBody);
    const LayerMaskFilter layerFilter(options.layerMask);
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    system->GetNarrowPhaseQuery().CollideShape(
        &shape, JPH::Vec3::sReplicate(1.0f),
        JPH::RMat44::sRotationTranslation(toJolt(rotation), JPH::RVec3(toJolt(center))), JPH::CollideShapeSettings(),
        JPH::RVec3::sZero(), collector, {}, layerFilter, filter);
    std::vector<Entity> found;
    for (const JPH::CollideShapeResult &hit : collector.mHits) {
      JPH::BodyLockRead lock(system->GetBodyLockInterface(), hit.mBodyID2);
      if (!lock.Succeeded())
        continue;
      const Entity entity = static_cast<Entity>(lock.GetBody().GetUserData());
      if (std::find(found.begin(), found.end(), entity) == found.end())
        found.push_back(entity);
    }
    return found;
  }

  // Whether the entity still has this very body (not destroyed, nor rebuilt as another since)
  bool hasBody(Entity entity, JPH::BodyID id) const {
    if (const auto it = bodies.find(entity); it != bodies.end())
      return it->second.id == id;
    if (const auto it = characters.find(entity); it != characters.end())
      return it->second.character->GetInnerBodyID() == id;
    if (const auto it = terrains.find(entity); it != terrains.end())
      return it->second.id == id;
    return false;
  }

  void removeRagdoll(RagdollRecord &record) {
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    for (auto &constraint : record.constraints)
      if (constraint)
        system->RemoveConstraint(constraint);
    record.constraints.clear();
    if (!record.ids.empty()) {
      bodyInterface.RemoveBodies(record.ids.data(), static_cast<int>(record.ids.size()));
      bodyInterface.DestroyBodies(record.ids.data(), static_cast<int>(record.ids.size()));
    }
    record.ids.clear();
    contactCollector.allowPair(record.owner, record.owner);
  }

  void removeAll() {
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    for (auto &[id, record] : ragdolls)
      removeRagdoll(record);
    ragdolls.clear();
    disabledCharacters.clear();
    carriedCharacters.clear();
    for (auto &[entity, record] : joints) // before the bodies they hold
      releaseJoint(entity, record);
    joints.clear();
    for (auto &[entity, record] : bodies) {
      bodyInterface.RemoveBody(record.id);
      bodyInterface.DestroyBody(record.id);
    }
    bodies.clear();
    for (auto &[entity, record] : terrains)
      removeTerrain(record);
    terrains.clear();
    characters.clear();
    pending.clear();
  }

  // The shapes made from a model's triangles, by what they were built from: bodies share them, and those built ahead
  // (adoptShapes) wait here for theirs. One that no body has had for a while is let go.
  struct ModelShape {
    JPH::ShapeRefC shape;
    uint64_t lastUse = 0; // in syncs
  };
  std::unordered_map<ShapeKey, ModelShape, ShapeKeyHash> modelShapes;
  uint64_t syncs = 0;
  size_t shapesBuilt = 0;

  void dropUnusedShapes() {
    constexpr uint64_t kEvery = 60, kKept = 120;
    ++syncs;
    if (syncs % kEvery != 0)
      return;
    for (auto it = modelShapes.begin(); it != modelShapes.end();) {
      if (it->second.shape->GetRefCount() > 1)
        it->second.lastUse = syncs;
      it = syncs - it->second.lastUse > kKept ? modelShapes.erase(it) : std::next(it);
    }
  }

  // The body's shape in world units: the component's size (or the model's bounds) times the entity's scale
  JPH::ShapeRefC buildShape(Entity entity, const RigidBody &body, const glm::vec3 &scale) {
    const Model *model = componentManager.tryGet<Model>(entity);
    const Mesh *mesh = model ? &resourceSystem.getMesh(model->meshHandle) : nullptr;
    const bool fromModel = body.size == glm::vec3(0.0f) && mesh;
    const glm::vec3 low = fromModel ? mesh->getBoundsMin() : -body.size * 0.5f;
    const glm::vec3 high = fromModel ? mesh->getBoundsMax() : body.size * 0.5f;
    const glm::vec3 half = glm::max((high - low) * 0.5f * glm::abs(scale), glm::vec3(0.01f));
    const glm::vec3 center = (low + high) * 0.5f * scale;

    BodyShape shape = body.shape;
    if ((shape == BodyShape::ConvexHull || shape == BodyShape::Mesh) && !mesh) {
      LOG_W("[Physics] Entity %d: a %s shape needs a Model; using a box", entity,
            shape == BodyShape::Mesh ? "Mesh" : "ConvexHull");
      shape = BodyShape::Box;
    }
    shape = shapeFor(shape, body.type);
    ShapeKey key{0, shape, scale};
    if (shape == BodyShape::ConvexHull || shape == BodyShape::Mesh) {
      key.collision = mesh->collisionId();
      if (const auto known = modelShapes.find(key); known != modelShapes.end()) {
        known->second.lastUse = syncs;
        return known->second.shape;
      }
    }

    JPH::ShapeSettings::ShapeResult result;
    bool centered = true; // the shapes made from the model's vertices are already where the model is
    switch (shape) {
    case BodyShape::Box: {
      const float convexRadius = std::min(0.05f, std::min(half.x, std::min(half.y, half.z)) * 0.5f);
      result = JPH::BoxShapeSettings(toJolt(half), convexRadius).Create();
      centered = false;
      break;
    }
    case BodyShape::Sphere:
      result = JPH::SphereShapeSettings(std::max(half.x, std::max(half.y, half.z))).Create();
      centered = false;
      break;
    case BodyShape::Capsule: {
      const float radius = std::max(half.x, half.z);
      result = JPH::CapsuleShapeSettings(std::max(half.y - radius, 0.01f), radius).Create();
      centered = false;
      break;
    }
    case BodyShape::ConvexHull:
    case BodyShape::Mesh:
      ++shapesBuilt;
      result = buildModelShape(shape, mesh->getCollisionVertices(), mesh->getCollisionIndices(), scale);
      if (!result.HasError() && key.collision != 0)
        modelShapes[key] = {result.Get(), syncs};
      break;
    }
    if (result.HasError()) {
      LOG_W("[Physics] Entity %d: could not build its shape (%s); using a box", entity, result.GetError().c_str());
      result = JPH::BoxShapeSettings(toJolt(half)).Create();
      centered = false;
    }
    if (!centered && glm::length(center) > 1e-4f)
      result = JPH::RotatedTranslatedShapeSettings(toJolt(center), JPH::Quat::sIdentity(), result.Get()).Create();
    return result.Get();
  }

  void createBody(Entity entity, const RigidBody &body, const Transform &transform) {
    JPH::ShapeRefC shape = buildShape(entity, body, transform.scale);
    const JPH::EMotionType motion = body.type == BodyType::Static    ? JPH::EMotionType::Static
                                    : body.type == BodyType::Dynamic ? JPH::EMotionType::Dynamic
                                                                     : JPH::EMotionType::Kinematic;
    JPH::BodyCreationSettings settings(shape, JPH::RVec3(toJolt(transform.position)), toJolt(rotationOf(transform)),
                                       motion,
                                       Layers::objectLayer(layers.resolve(body.layer), body.type != BodyType::Static));
    settings.mUserData = static_cast<JPH::uint64>(entity);
    settings.mFriction = body.friction;
    settings.mRestitution = body.restitution;
    settings.mLinearDamping = body.linearDamping;
    settings.mAngularDamping = body.angularDamping;
    settings.mGravityFactor = body.gravityScale;
    settings.mIsSensor = body.sensor;
    if (body.lockRotation)
      settings.mAllowedDOFs =
          JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ;
    if (body.mass > 0.0f) {
      settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
      settings.mMassPropertiesOverride.mMass = body.mass;
    }
    const JPH::BodyID id = system->GetBodyInterface().CreateAndAddBody(
        settings, body.type == BodyType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (id.IsInvalid()) {
      LOG_W("[Physics] Entity %d: no room for another body", entity);
      return;
    }
    const Model *model = componentManager.tryGet<Model>(entity);
    bodies[entity] = BodyRecord{id, body, transform.scale, model ? model->meshHandle : UINT32_MAX, transform};
    bodies[entity].motion.jump({transform.position, rotationOf(transform)});
    if (pending.empty())
      return;
    if (auto it = pending.find(entity); it != pending.end()) {
      JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
      const PendingMotion &queued = it->second;
      if (body.type == BodyType::Dynamic) {
        if (queued.linear)
          bodyInterface.SetLinearVelocity(id, toJolt(*queued.linear));
        if (queued.angular)
          bodyInterface.SetAngularVelocity(id, toJolt(*queued.angular));
        bodyInterface.AddImpulse(id, toJolt(queued.impulse));
        bodyInterface.AddAngularImpulse(id, toJolt(queued.angularImpulse));
        for (const auto &[impulse, point] : queued.impulsesAt)
          bodyInterface.AddImpulse(id, toJolt(impulse), JPH::RVec3(toJolt(point)));
      }
      pending.erase(it);
    }
  }

  void createCharacter(Entity entity, const CharacterController &controller, const Transform &transform) {
    const CharacterCapsule capsule = characterCapsule(controller, transform.scale);
    const float radius = std::max(capsule.radius, 0.05f);
    const float halfCylinder = std::max(capsule.height * 0.5f - radius, 0.01f);
    JPH::CharacterVirtualSettings settings;
    settings.mShape = new JPH::CapsuleShape(halfCylinder, radius);
    settings.mMaxSlopeAngle = glm::radians(controller.maxSlope);
    // Contacts below the lower sphere's middle are ground
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), halfCylinder);
    settings.mMass = 70.0f;
    settings.mMaxStrength = 200.0f; // how hard it pushes dynamic bodies
    // A kinematic capsule that it carries along: without it, the character is not in the physics world, so dynamic
    // bodies fall and roll through it (it then shoves them out slowly). A little wider than the character's own
    // capsule, so what rests on it stays out of the character's padding: a box sunk into its head with the floor under
    // its feet would pin it in place. The character itself skips it; raycasts and the navigation's capsule test skip
    // it too (see isCharacter).
    settings.mInnerBodyShape = new JPH::CapsuleShape(halfCylinder, radius + 0.05f);
    settings.mInnerBodyLayer = Layers::objectLayer(layers.resolve(controller.layer), true);
    JPH::Ref<JPH::CharacterVirtual> character =
        new JPH::CharacterVirtual(&settings, JPH::RVec3(toJolt(transform.position)), JPH::Quat::sIdentity(),
                                  static_cast<JPH::uint64>(entity), system.get());
    characters[entity] =
        CharacterRecord{character, controller,       capsule.radius,   capsule.height,
                        transform, controller.layer, layers.version(), layers.resolve(controller.layer)};
    characters[entity].motion.jump({transform.position, {}});
  }

  // Bodies and characters for the components there are now, with Transforms moved from outside handed over
  // A static body jumps to where game code moves it, with no velocity: what it hits is pushed out of it but gets no
  // push, which looks like broken physics. Moving it once (a level change) is fine; moving it frame after frame (a
  // spinning wall, a moving platform) means it should be kinematic: said once per body. Only while simulating, so
  // dragging it in the editor does not count.
  void warnIfStaticMoves(Entity entity, BodyRecord &record) {
    if (!simulating || record.warnedMoving)
      return;
    constexpr uint64_t kGapSteps = 4; // a frame can hold several steps (two at 30 fps) and only its first sees the move
    constexpr int kWarnAfterMoves = 15; // a quarter of a second at 60 fps
    const bool continued = record.movedSteps > 0 && step - record.lastMovedStep <= kGapSteps;
    record.movedSteps = continued ? record.movedSteps + 1 : 1;
    record.lastMovedStep = step;
    if (record.movedSteps < kWarnAfterMoves)
      return;
    record.warnedMoving = true;
    const Name *name = componentManager.tryGet<Name>(entity);
    const std::string who = name && !name->name.empty()
                                ? "\"" + name->name + "\" (entity " + std::to_string(entity) + ")"
                                : "Entity " + std::to_string(entity);
    LOG_W("[Physics] %s is a static body that keeps being moved: it pushes what it meets without giving it any "
          "velocity. Make its RigidBody kinematic for moving walls, platforms and doors",
          who.c_str());
  }

  void sync(float stepTime) {
    dropUnusedShapes();
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    // Layers renamed, removed or reconfigured since the last sync: numbers are looked up again below
    const bool layersChanged = layersVersion != layers.version();
    layersVersion = layers.version();
    bool layerMoved = false; // a body changed layer: what rested on it or beside it has to look again

    // Gone: the entity, its component, or (for a body) it became a character
    for (auto it = bodies.begin(); it != bodies.end();) {
      const RigidBody *body = componentManager.tryGet<RigidBody>(it->first);
      if (!body || !componentManager.has<Transform>(it->first) ||
          componentManager.has<CharacterController>(it->first)) {
        releaseJointsOf(it->first);
        bodyInterface.RemoveBody(it->second.id);
        bodyInterface.DestroyBody(it->second.id);
        it = bodies.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = characters.begin(); it != characters.end();) {
      if (!componentManager.has<CharacterController>(it->first) || !componentManager.has<Transform>(it->first) ||
          disabledCharacters.count(it->first) > 0)
        it = characters.erase(it);
      else
        ++it;
    }
    for (auto it = disabledCharacters.begin(); it != disabledCharacters.end();) // a gone entity's number may be reused
      it = componentManager.has<CharacterController>(*it) ? std::next(it) : disabledCharacters.erase(it);
    for (auto it = carriedCharacters.begin(); it != carriedCharacters.end();)
      it = componentManager.has<CharacterController>(it->first) ? std::next(it) : carriedCharacters.erase(it);

    componentManager.forEachComponent<RigidBody>([&](Entity entity, RigidBody &body) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!transform || componentManager.has<CharacterController>(entity))
        return;
      auto it = bodies.find(entity);
      const Model *model = componentManager.tryGet<Model>(entity);
      const uint32_t meshHandle = model ? model->meshHandle : UINT32_MAX;
      if (it != bodies.end() && (it->second.settings != body || it->second.scale != transform->scale ||
                                 it->second.meshHandle != meshHandle)) {
        // Changed: built again, keeping the motion a dynamic body had (a hit, a push) unless game code set another
        if (it->second.settings.type == BodyType::Dynamic && body.type == BodyType::Dynamic) {
          PendingMotion &motion = pending[entity];
          if (!motion.linear)
            motion.linear = toGlm(bodyInterface.GetLinearVelocity(it->second.id));
          if (!motion.angular && !body.lockRotation)
            motion.angular = toGlm(bodyInterface.GetAngularVelocity(it->second.id));
        }
        releaseJointsOf(entity); // built again after the new body, below
        bodyInterface.RemoveBody(it->second.id);
        bodyInterface.DestroyBody(it->second.id);
        bodies.erase(it);
        it = bodies.end();
      }
      if (it == bodies.end()) {
        createBody(entity, body, *transform);
        return;
      }
      BodyRecord &record = it->second;
      if (layersChanged || record.settings.layer != body.layer) {
        bodyInterface.SetObjectLayer(record.id,
                                     Layers::objectLayer(layers.resolve(body.layer), body.type != BodyType::Static));
        record.settings.layer = body.layer;
        layerMoved = true;
      }
      const JPH::RVec3 position(toJolt(transform->position));
      const JPH::Quat rotation = toJolt(rotationOf(*transform));
      if (body.type == BodyType::Kinematic) {
        // Kinematic bodies are driven by their Transform, smoothly, so they push what they meet
        bodyInterface.MoveKinematic(record.id, position, rotation, stepTime);
        record.written = *transform;
      } else if (*transform != record.written) {
        // Moved by game code or the editor: the body jumps there, and its joints are built again where it is now
        // (what was not moved of an interpolated Transform stays where the simulation has it)
        releaseJointsOf(entity);
        Pose pose{transform->position, rotationOf(*transform)};
        if (body.type == BodyType::Dynamic) {
          if (transform->position == record.written.position)
            pose.position = record.motion.current.position;
          if (transform->rotation == record.written.rotation)
            pose.rotation = record.motion.current.rotation;
        }
        record.motion.jump(pose);
        bodyInterface.SetPositionAndRotation(record.id, JPH::RVec3(toJolt(pose.position)), toJolt(pose.rotation),
                                             body.type == BodyType::Static ? JPH::EActivation::DontActivate
                                                                           : JPH::EActivation::Activate);
        record.written = *transform;
        if (body.type == BodyType::Static)
          warnIfStaticMoves(entity, record);
      }
    });
    syncTerrains();
    pending.clear(); // for entities that never got a body (destroyed, or no longer dynamic)
    // Sleeping bodies do not notice that what they rest on stopped colliding with them
    if (layerMoved)
      for (const auto &[entity, record] : bodies)
        if (record.settings.type != BodyType::Static)
          bodyInterface.ActivateBody(record.id);

    componentManager.forEachComponent<CharacterController>([&](Entity entity, CharacterController &controller) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!transform || disabledCharacters.count(entity) > 0)
        return;
      auto it = characters.find(entity);
      const CharacterCapsule capsule = characterCapsule(controller, transform->scale);
      if (it != characters.end() && (it->second.radius != capsule.radius || it->second.height != capsule.height ||
                                     it->second.settings.maxSlope != controller.maxSlope)) {
        characters.erase(it); // its shape changed: built again
        it = characters.end();
      }
      if (it == characters.end()) {
        createCharacter(entity, controller, *transform);
        return;
      }
      if (*transform != it->second.written) {
        // Only when the position changed: a script that turns the character each frame must not set it back to the
        // interpolated place it is shown at
        if (transform->position != it->second.written.position) {
          it->second.character->SetPosition(JPH::RVec3(toJolt(transform->position)));
          it->second.motion.jump({transform->position, {}});
        }
        it->second.written = *transform;
      }
    });

    syncJoints();
  }

  // ---- Joints ----

  // Jolt lets a body sleep when it stops, which would leave a motor that is pushing on a stalled body idle until
  // something woke it: bodies a motor drives never sleep
  void setSleepAllowed(Entity entity, bool allowed) {
    const auto it = bodies.find(entity);
    if (it == bodies.end())
      return;
    JPH::BodyLockWrite lock(system->GetBodyLockInterface(), it->second.id);
    if (lock.Succeeded())
      lock.GetBody().SetAllowSleeping(allowed);
  }

  void wakeBody(Entity entity) {
    const auto it = bodies.find(entity);
    if (it != bodies.end() && it->second.settings.type != BodyType::Static)
      system->GetBodyInterface().ActivateBody(it->second.id);
  }

  // Takes the constraint out of the world (the record stays, to be built again)
  void releaseJoint(Entity owner, JointRecord &record) {
    if (record.constraint) {
      system->RemoveConstraint(record.constraint);
      record.constraint = nullptr;
      setSleepAllowed(owner, true);
      wakeBody(owner);
      if (record.connected != -1)
        wakeBody(record.connected);
    }
    if (record.pairIgnored && record.connected != -1)
      contactCollector.allowPair(owner, record.connected);
    record.pairIgnored = false;
    record.connected = -1;
  }

  // Before a body goes away (or is built again, or jumps): the constraints that hold it, as owner or as target
  void releaseJointsOf(Entity entity) {
    if (joints.empty())
      return;
    for (auto &[owner, record] : joints)
      if (record.constraint && (owner == entity || record.connected == entity))
        releaseJoint(owner, record);
  }

  void warnJointOnce(Entity owner, JointRecord &record, const char *reason) {
    if (record.warned)
      return;
    record.warned = true;
    const Name *name = componentManager.tryGet<Name>(owner);
    LOG_W("[Physics] %s%s%s: joint not built yet: %s", name && !name->name.empty() ? "\"" : "Entity ",
          name && !name->name.empty() ? name->name.c_str() : std::to_string(owner).c_str(),
          name && !name->name.empty() ? "\"" : "", reason);
  }

  // The entity a joint's target name names (the lowest entity number with a Transform, like a CameraRig's target);
  // looked up again when the name changes or the entity is gone, but not every step while it is missing
  bool findJointTarget(JointRecord &record, const std::string &name) {
    if (record.resolved != -1 && record.resolvedName == name) {
      const Name *current = componentManager.tryGet<Name>(record.resolved);
      if (current && current->name == name && componentManager.has<Transform>(record.resolved))
        return true;
    }
    if (record.resolvedName == name && jointTicks < record.nextLookup)
      return false;
    record.nextLookup = jointTicks + 15;
    record.resolvedName = name;
    Entity found = -1;
    componentManager.forEachComponent<Name>([&](Entity entity, Name &candidate) {
      if (candidate.name == name && (found == -1 || entity < found) && componentManager.has<Transform>(entity))
        found = entity;
    });
    record.resolved = found;
    return found != -1;
  }

  // A body's pose as Jolt has it, with the entity's scale: where an anchor in its own space is in the world
  struct Frame {
    glm::vec3 position;
    glm::quat rotation;
    glm::vec3 scale;
    glm::vec3 point(const glm::vec3 &local) const { return position + rotation * (local * scale); }
  };
  Frame frameOf(const BodyRecord &record) {
    JPH::RVec3 position;
    JPH::Quat rotation;
    system->GetBodyInterface().GetPositionAndRotation(record.id, position, rotation);
    return {toGlm(JPH::Vec3(position)), toGlm(rotation), record.scale};
  }

  // The joint with each motor and spring number the physics cannot take replaced by the last good one (`last`), or
  // nothing when all are fine, as they almost always are. An infinite force is fine: a motor without a limit.
  std::optional<Joint> withUsableMotor(Entity owner, const Joint &joint, const Joint &last) {
    if (std::isfinite(joint.motorSpeed) && std::isfinite(joint.motorTarget) && !std::isnan(joint.maxMotorForce) &&
        std::isfinite(joint.springFrequency) && std::isfinite(joint.springDamping))
      return std::nullopt;
    Joint good = joint;
    if (!usable(owner, "motor speed", glm::vec3(joint.motorSpeed)))
      good.motorSpeed = last.motorSpeed;
    if (!usable(owner, "motor target", glm::vec3(joint.motorTarget)))
      good.motorTarget = last.motorTarget;
    if (std::isnan(joint.maxMotorForce) && !usable(owner, "motor force", glm::vec3(joint.maxMotorForce)))
      good.maxMotorForce = last.maxMotorForce;
    if (!usable(owner, "spring frequency", glm::vec3(joint.springFrequency)))
      good.springFrequency = last.springFrequency;
    if (!usable(owner, "spring damping", glm::vec3(joint.springDamping)))
      good.springDamping = last.springDamping;
    return good;
  }

  // Pushes the motor, spring and force limit onto the live constraint, and wakes the bodies when it changes (a sleeping
  // body would not feel a motor that was just switched on)
  void applyJointMotor(Entity owner, JointRecord &record, const Joint &joint, bool wake) {
    const float frequency = joint.springFrequency > 0.0f ? joint.springFrequency : 10.0f; // a position motor needs one
    const JPH::SpringSettings spring(JPH::ESpringMode::FrequencyAndDamping, frequency,
                                     std::max(joint.springDamping, 0.0f));
    const float force = std::max(joint.maxMotorForce, 0.0f);
    JPH::EMotorState state = JPH::EMotorState::Off;
    if (joint.motor == JointMotor::Velocity)
      state = JPH::EMotorState::Velocity;
    else if (joint.motor == JointMotor::Position)
      state = JPH::EMotorState::Position;
    bool driven = false;
    switch (joint.type) {
    case JointType::Hinge: {
      auto &hinge = static_cast<JPH::HingeConstraint &>(*record.constraint);
      hinge.GetMotorSettings().mSpringSettings = spring;
      hinge.GetMotorSettings().SetTorqueLimit(force);
      hinge.SetTargetAngularVelocity(glm::radians(joint.motorSpeed));
      hinge.SetTargetAngle(glm::radians(joint.motorTarget));
      hinge.SetMotorState(state);
      driven = state != JPH::EMotorState::Off;
      break;
    }
    case JointType::Slider: {
      auto &slider = static_cast<JPH::SliderConstraint &>(*record.constraint);
      slider.GetMotorSettings().mSpringSettings = spring;
      slider.GetMotorSettings().SetForceLimit(force);
      slider.SetTargetVelocity(joint.motorSpeed);
      slider.SetTargetPosition(joint.motorTarget);
      slider.SetMotorState(state);
      driven = state != JPH::EMotorState::Off;
      break;
    }
    case JointType::Distance: {
      // The spring softens the limits; 0 keeps them hard
      auto &distance = static_cast<JPH::DistanceConstraint &>(*record.constraint);
      distance.SetLimitsSpringSettings(JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping,
                                                           std::max(joint.springFrequency, 0.0f),
                                                           std::max(joint.springDamping, 0.0f)));
      break;
    }
    case JointType::Fixed:
    case JointType::Configurable: // no motor
      driven = false;
      break;
    }
    setSleepAllowed(owner, !driven);
    if (wake) {
      wakeBody(owner);
      if (record.connected != -1)
        wakeBody(record.connected);
    }
  }

  // The constraint for a Joint component, if both its bodies exist (a reason is logged once when they do not)
  void buildJoint(Entity owner, JointRecord &record, const Joint &joint) {
    const auto ownerBody = bodies.find(owner);
    if (ownerBody == bodies.end()) {
      warnJointOnce(owner, record, "the entity has no RigidBody to hold it");
      return;
    }
    Entity other = -1;
    const BodyRecord *otherBody = nullptr;
    if (!joint.target.empty()) {
      if (!findJointTarget(record, joint.target)) {
        warnJointOnce(owner, record, ("no entity is named \"" + joint.target + "\"").c_str());
        return;
      }
      other = record.resolved;
      const auto found = bodies.find(other);
      if (other == owner || found == bodies.end()) {
        warnJointOnce(owner, record,
                      other == owner ? "its target is the entity itself"
                                     : ("its target \"" + joint.target + "\" has no RigidBody").c_str());
        return;
      }
      otherBody = &found->second;
    }

    // Body 1 is the target (or the world) and body 2 this entity: Jolt measures a hinge's angle and a slider's position
    // of body 2 relative to body 1, so this way they grow in the direction the axis points (a hinge turns right-handed)
    const Frame mine = frameOf(ownerBody->second);
    const glm::vec3 pivot = mine.point(joint.anchor);
    glm::vec3 axis = mine.rotation * joint.axis;
    axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
    const JPH::Vec3 axisJolt = toJolt(axis);
    const JPH::Vec3 normalJolt = axisJolt.GetNormalizedPerpendicular();
    const JPH::RVec3 pivotJolt(toJolt(pivot));

    JPH::Ref<JPH::TwoBodyConstraintSettings> settings;
    switch (joint.type) {
    case JointType::Hinge: {
      auto *hinge = new JPH::HingeConstraintSettings();
      hinge->mSpace = JPH::EConstraintSpace::WorldSpace;
      hinge->mPoint1 = hinge->mPoint2 = pivotJolt;
      hinge->mHingeAxis1 = hinge->mHingeAxis2 = axisJolt;
      hinge->mNormalAxis1 = hinge->mNormalAxis2 = normalJolt;
      if (joint.limits) {
        hinge->mLimitsMin = std::clamp(glm::radians(joint.min), -JPH::JPH_PI, 0.0f);
        hinge->mLimitsMax = std::clamp(glm::radians(joint.max), 0.0f, JPH::JPH_PI);
        if (hinge->mLimitsMax - hinge->mLimitsMin < 1e-4f)
          hinge->mLimitsMax =
              hinge->mLimitsMin + 1e-4f; // no turning at all is a Fixed joint, but a range of 0 is a mistake
      }
      settings = hinge;
      break;
    }
    case JointType::Slider: {
      auto *slider = new JPH::SliderConstraintSettings();
      slider->mSpace = JPH::EConstraintSpace::WorldSpace;
      slider->mAutoDetectPoint = false;
      slider->mPoint1 = slider->mPoint2 = pivotJolt;
      slider->mSliderAxis1 = slider->mSliderAxis2 = axisJolt;
      slider->mNormalAxis1 = slider->mNormalAxis2 = normalJolt;
      if (joint.limits) {
        slider->mLimitsMin = std::min(joint.min, 0.0f);
        slider->mLimitsMax = std::max(joint.max, 0.0f);
        if (slider->mLimitsMax - slider->mLimitsMin < 1e-4f)
          slider->mLimitsMax = slider->mLimitsMin + 1e-4f;
      }
      settings = slider;
      break;
    }
    case JointType::Fixed: {
      auto *fixed = new JPH::FixedConstraintSettings();
      fixed->mSpace = JPH::EConstraintSpace::WorldSpace;
      // Welded at the anchor in the pose they are in now: what it holds (breakTorque) is measured about that point
      fixed->mAutoDetectPoint = false;
      fixed->mPoint1 = fixed->mPoint2 = pivotJolt;
      fixed->mAxisX1 = fixed->mAxisX2 = JPH::Vec3::sAxisX();
      fixed->mAxisY1 = fixed->mAxisY2 = JPH::Vec3::sAxisY();
      settings = fixed;
      break;
    }
    case JointType::Configurable: {
      auto *six = new JPH::SixDOFConstraintSettings();
      six->mSpace = JPH::EConstraintSpace::WorldSpace;
      six->mPosition1 = six->mPosition2 = pivotJolt;
      glm::vec3 second = mine.rotation * joint.secondaryAxis;
      second -= axis * glm::dot(second, axis);
      const JPH::Vec3 secondJolt = glm::length(second) > 1e-6f ? toJolt(glm::normalize(second)) : normalJolt;
      six->mAxisX1 = six->mAxisX2 = axisJolt;
      six->mAxisY1 = six->mAxisY2 = secondJolt;
      six->mSwingType = JPH::ESwingType::Pyramid; // limits that need not be the same on both sides
      using Axis = JPH::SixDOFConstraintSettings::EAxis;
      const JointAxis modes[6] = {joint.linearX,  joint.linearY,  joint.linearZ,
                                  joint.angularX, joint.angularY, joint.angularZ};
      for (int i = 0; i < 6; ++i) {
        const auto which = static_cast<Axis>(i);
        if (modes[i] == JointAxis::Free) {
          six->MakeFreeAxis(which);
        } else if (modes[i] == JointAxis::Locked) {
          six->MakeFixedAxis(which);
        } else if (i < 3) {
          const float low = std::min(joint.linearMin[i], 0.0f), high = std::max(joint.linearMax[i], 0.0f);
          six->SetLimitedAxis(which, low, std::max(high, low + 1e-4f));
        } else {
          const float low = glm::radians(std::clamp(joint.angularMin[i - 3], -180.0f, 0.0f));
          const float high = glm::radians(std::clamp(joint.angularMax[i - 3], 0.0f, 180.0f));
          six->SetLimitedAxis(which, low, std::max(high, low + 1e-4f));
        }
      }
      if (joint.springFrequency > 0.0f)
        for (int i = 0; i < 3; ++i)
          six->mLimitsSpringSettings[i] = JPH::SpringSettings(
              JPH::ESpringMode::FrequencyAndDamping, joint.springFrequency, std::max(joint.springDamping, 0.0f));
      settings = six;
      break;
    }
    case JointType::Distance: {
      auto *distance = new JPH::DistanceConstraintSettings();
      distance->mSpace = JPH::EConstraintSpace::WorldSpace;
      distance->mPoint1 =
          JPH::RVec3(toJolt(otherBody ? frameOf(*otherBody).point(joint.targetAnchor) : joint.targetAnchor));
      distance->mPoint2 = pivotJolt;
      if (joint.minDistance > 0.0f || joint.maxDistance > 0.0f) {
        distance->mMinDistance = std::max(joint.minDistance, 0.0f);
        distance->mMaxDistance = std::max(joint.maxDistance, distance->mMinDistance);
      } // else both stay -1: the distance the points are at now
      if (joint.springFrequency > 0.0f)
        distance->mLimitsSpringSettings = JPH::SpringSettings(
            JPH::ESpringMode::FrequencyAndDamping, joint.springFrequency, std::max(joint.springDamping, 0.0f));
      settings = distance;
      break;
    }
    }

    JPH::Ref<JPH::TwoBodyConstraint> constraint;
    if (otherBody) {
      const JPH::BodyID ids[2] = {otherBody->id, ownerBody->second.id};
      JPH::BodyLockMultiWrite lock(system->GetBodyLockInterface(), ids, 2);
      if (!lock.GetBody(0) || !lock.GetBody(1))
        return;
      constraint = settings->Create(*lock.GetBody(0), *lock.GetBody(1));
    } else {
      JPH::BodyLockWrite lock(system->GetBodyLockInterface(), ownerBody->second.id);
      if (!lock.Succeeded())
        return;
      constraint = settings->Create(JPH::Body::sFixedToWorld, lock.GetBody());
    }
    if (!constraint)
      return;
    system->AddConstraint(constraint);
    record.constraint = constraint;
    record.built = joint;
    record.connected = other;
    record.warned = false;
    if (other != -1 && !joint.collideConnected) {
      contactCollector.ignorePair(owner, other);
      record.pairIgnored = true;
    }
    applyJointMotor(owner, record, joint, true);
  }

  // What a joint held during the last step: the force and torque its constraint applied (Jolt's lambdas are impulses)
  static void jointLoad(JointType type, JPH::TwoBodyConstraint &constraint, float step, float &force, float &torque) {
    switch (type) {
    case JointType::Hinge: {
      auto &c = static_cast<JPH::HingeConstraint &>(constraint);
      force = c.GetTotalLambdaPosition().Length();
      const JPH::Vector<2> r = c.GetTotalLambdaRotation();
      torque = std::sqrt(r[0] * r[0] + r[1] * r[1]) + std::fabs(c.GetTotalLambdaRotationLimits());
      break;
    }
    case JointType::Slider: {
      auto &c = static_cast<JPH::SliderConstraint &>(constraint);
      const JPH::Vector<2> p = c.GetTotalLambdaPosition();
      force = std::sqrt(p[0] * p[0] + p[1] * p[1]) + std::fabs(c.GetTotalLambdaPositionLimits());
      torque = c.GetTotalLambdaRotation().Length();
      break;
    }
    case JointType::Fixed: {
      auto &c = static_cast<JPH::FixedConstraint &>(constraint);
      force = c.GetTotalLambdaPosition().Length();
      torque = c.GetTotalLambdaRotation().Length();
      break;
    }
    case JointType::Distance:
      force = std::fabs(static_cast<JPH::DistanceConstraint &>(constraint).GetTotalLambdaPosition());
      torque = 0.0f;
      break;
    case JointType::Configurable: {
      auto &c = static_cast<JPH::SixDOFConstraint &>(constraint);
      force = c.GetTotalLambdaPosition().Length();
      torque = c.GetTotalLambdaRotation().Length();
      break;
    }
    }
    force /= step;
    torque /= step;
  }

  // After a step: the joints past their break force or torque come apart
  void breakJoints(float stepTime) {
    for (auto &[owner, record] : joints) {
      if (!record.constraint)
        continue;
      const Joint *joint = componentManager.tryGet<Joint>(owner);
      if (!joint || (joint->breakForce <= 0.0f && joint->breakTorque <= 0.0f))
        continue;
      float force = 0.0f, torque = 0.0f;
      jointLoad(record.built.type, *record.constraint, stepTime, force, torque);
      if ((joint->breakForce > 0.0f && force > joint->breakForce) ||
          (joint->breakTorque > 0.0f && torque > joint->breakTorque)) {
        releaseJoint(owner, record);
        record.broken = true;
        jointBreaks.push_back({owner, force, torque});
      }
    }
  }

  void syncJoints() {
    ++jointTicks;
    for (auto it = joints.begin(); it != joints.end();) {
      if (!componentManager.has<Joint>(it->first) || !componentManager.has<Transform>(it->first)) {
        releaseJoint(it->first, it->second);
        it = joints.erase(it);
      } else {
        ++it;
      }
    }
    componentManager.forEachComponent<Joint>([&](Entity owner, Joint &asked) {
      if (!componentManager.has<Transform>(owner))
        return;
      JointRecord &record = joints[owner];
      const std::optional<Joint> repaired = withUsableMotor(owner, asked, record.built);
      const Joint &joint = repaired ? *repaired : asked;
      if (record.broken) {
        if (record.built == joint)
          return;              // stays apart
        record.broken = false; // changed: built again
      }
      if (record.constraint) {
        // Built again for what it was built from, or when its target was renamed (the name is what it follows)
        const Name *targetName = record.connected != -1 ? componentManager.tryGet<Name>(record.connected) : nullptr;
        if (record.built != joint || (record.connected != -1 && (!targetName || targetName->name != joint.target))) {
          releaseJoint(owner, record);
          record.warned = false;
        } else if (!record.built.sameMotor(joint)) {
          record.built = joint;
          applyJointMotor(owner, record, joint, true);
        }
      }
      if (!record.constraint)
        buildJoint(owner, record, joint);
    });
  }

  // Lets the characters' moves see every body but a ragdoll's pieces and those of a companion
  class InTheWay final : public JPH::BodyFilter {
  public:
    std::optional<Entity> companion;
    bool ShouldCollideLocked(const JPH::Body &body) const override {
      return (body.GetUserData() & kRagdollMark) == 0 &&
             (!companion || static_cast<Entity>(body.GetUserData()) != *companion);
    }
  };

  void updateCharacters(float stepTime) {
    for (auto &[entity, record] : characters)
      if (following.empty() || following.count(entity) == 0)
        updateCharacter(entity, record, stepTime);
    for (auto &[entity, follow] : following) { // after the ones they follow, to be beside them in the same step
      if (const auto it = characters.find(entity); it != characters.end())
        updateCharacter(entity, it->second, stepTime, &follow);
      follow.within = std::max(follow.within - stepTime, 0.0f);
    }
  }

  // From it to where the one it follows wants it; nothing when that one is gone
  std::optional<glm::vec3> followWay(const CharacterFollow &follow, const JPH::CharacterVirtual &character) const {
    glm::vec3 leader;
    if (const auto it = characters.find(follow.leader); it != characters.end())
      leader = toGlm(JPH::Vec3(it->second.character->GetPosition()));
    else if (const Transform *transform = componentManager.tryGet<Transform>(follow.leader))
      leader = transform->position;
    else
      return std::nullopt;
    return leader + follow.away - toGlm(JPH::Vec3(character.GetPosition()));
  }

  void updateCharacter(Entity entity, CharacterRecord &record, float stepTime,
                       const CharacterFollow *follow = nullptr) {
    const JPH::Vec3 gravity = system->GetGravity();
    CharacterController &controller = componentManager.get<CharacterController>(entity);
    JPH::CharacterVirtual &character = *record.character;
    if (record.layerName != controller.layer || record.layerVersion != layers.version()) {
      record.layerName = controller.layer;
      record.layerVersion = layers.version();
      record.layerIndex = layers.resolve(controller.layer);
      system->GetBodyInterface().SetObjectLayer(character.GetInnerBodyID(),
                                                Layers::objectLayer(record.layerIndex, true));
    }
    if (carriedCharacters.count(entity) > 0) {
      character.SetLinearVelocity(JPH::Vec3::sZero()); // it falls from rest once it is let go
      controller.jump = 0.0f;
      record.launch.reset();
      return;
    }
    const JPH::ObjectLayer objectLayer = Layers::objectLayer(record.layerIndex, true);
    character.UpdateGroundVelocity();
    const bool onGround = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;

    // On the ground it moves with the ground (a moving platform) and jumps from it; in the air it keeps its
    // vertical speed. Gravity pulls either way, and it goes where the game asks horizontally.
    JPH::Vec3 velocity =
        onGround ? character.GetGroundVelocity() : JPH::Vec3(0.0f, character.GetLinearVelocity().GetY(), 0.0f);
    if (record.launch)
      velocity = JPH::Vec3(0.0f, *record.launch, 0.0f);
    record.launch.reset();
    if (onGround && usable(entity, "jump", glm::vec3(controller.jump)) && controller.jump > 0.0f)
      velocity += JPH::Vec3(0.0f, controller.jump, 0.0f);
    controller.jump = 0.0f;
    const float gravityScale =
        usable(entity, "gravity scale", glm::vec3(controller.gravityScale)) ? controller.gravityScale : 1.0f;
    velocity += gravity * gravityScale * stepTime;
    const glm::vec3 move(controller.move.x, 0.0f, controller.move.z);
    if (usable(entity, "move", move))
      velocity += toJolt(move);
    if (const std::optional<glm::vec3> way = follow ? followWay(*follow, character) : std::nullopt) {
      const glm::vec3 to = *way / std::max(follow->within, stepTime);
      velocity = JPH::Vec3(to.x, follow->raised ? to.y : velocity.GetY(), to.z);
    }
    character.SetLinearVelocity(velocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings update;
    update.mWalkStairsStepUp = JPH::Vec3(0.0f, controller.stepHeight, 0.0f);
    if (follow && follow->raised) { // not on the ground: nothing to climb, nor to be kept on
      update.mWalkStairsStepUp = JPH::Vec3::sZero();
      update.mStickToFloorStepDown = JPH::Vec3::sZero();
    }
    // A ragdoll is not ground or a wall to it: it walks through the bodies lying there (as in the souls games), and
    // its inner body, which moves with it, shoves the pieces it meets out of the way
    InTheWay inTheWay;
    if (const auto it = companions.find(entity); it != companions.end())
      inTheWay.companion = it->second;
    character.ExtendedUpdate(stepTime, gravity * gravityScale, update,
                             system->GetDefaultBroadPhaseLayerFilter(objectLayer),
                             system->GetDefaultLayerFilter(objectLayer), inTheWay, {}, *tempAllocator);
    if (follow && follow->raised) { // not the speed of getting there, which is what is left if it is let go now
      const std::optional<glm::vec3> left = followWay(*follow, character);
      const bool blocked = !left || (follow->within <= 0.0f && glm::length(*left) > 0.05f);
      character.SetLinearVelocity(JPH::Vec3(0.0f, blocked ? 0.0f : follow->rise, 0.0f));
    }
  }

  void writeBack() {
    JPH::BodyInterface &bodyInterface = system->GetBodyInterface();
    for (auto &[entity, record] : bodies) {
      if (record.settings.type != BodyType::Dynamic)
        continue;
      Transform &transform = componentManager.get<Transform>(entity);
      JPH::RVec3 position;
      JPH::Quat rotation;
      bodyInterface.GetPositionAndRotation(record.id, position, rotation);
      record.motion.advance({toGlm(JPH::Vec3(position)), toGlm(rotation)});
      show(transform, record.motion.current);
      record.written = transform;
    }
    for (auto &[entity, record] : characters) {
      Transform &transform = componentManager.get<Transform>(entity);
      CharacterController &controller = componentManager.get<CharacterController>(entity);
      transform.position = toGlm(JPH::Vec3(record.character->GetPosition()));
      controller.onGround = record.character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
      controller.velocity = toGlm(record.character->GetLinearVelocity());
      if (const auto carried = carriedCharacters.find(entity); carried != carriedCharacters.end()) {
        controller.onGround = carried->second.has_value();
        controller.velocity = carried->second.value_or(glm::vec3(0.0f));
      }
      record.motion.advance({transform.position, {}});
      record.written = transform;
    }
  }

  // The pose in the Transform, its rotation back to degrees through the same Y, X, Z decomposition as the editor's
  static void show(Transform &transform, const Pose &pose) {
    const Transform placed =
        TransformSystem::decompose(glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation));
    transform.position = placed.position;
    transform.rotation = placed.rotation;
  }

  // Frames come between steps: shows what moves at `alpha` of the way from the last step but one to the last. A
  // Transform that game code changed since is left as it is, for the next sync.
  void interpolate(float alpha) {
    for (auto &[entity, record] : bodies) {
      if (record.settings.type != BodyType::Dynamic || record.motion.settled)
        continue;
      Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!transform || *transform != record.written)
        continue;
      const Motion &motion = record.motion;
      show(*transform, {glm::mix(motion.previous.position, motion.current.position, alpha),
                        glm::slerp(motion.previous.rotation, motion.current.rotation, alpha)});
      record.written = *transform;
    }
    for (auto &[entity, record] : characters) {
      Transform *transform = componentManager.tryGet<Transform>(entity);
      if (record.motion.settled || !transform || transform->position != record.written.position)
        continue;
      transform->position = glm::mix(record.motion.previous.position, record.motion.current.position, alpha);
      record.written.position = transform->position;
    }
  }

  const BodyRecord *dynamicBody(Entity entity) const {
    auto it = bodies.find(entity);
    return it != bodies.end() && it->second.settings.type == BodyType::Dynamic ? &it->second : nullptr;
  }
};

PhysicsSystem::PhysicsSystem(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                             TransformSystem &transformSystem, const CollisionLayers &layers)
    : m_impl(std::make_unique<Impl>(componentManager, resourceSystem, transformSystem, layers)) {}

PhysicsSystem::~PhysicsSystem() = default;

void PhysicsSystem::update(float deltaTime) {
  Impl &impl = *m_impl;
  impl.contacts.clear();
  impl.contactEnds.clear();
  impl.jointBreaks.clear();
  if (!(deltaTime > 0.0f)) {  // NaN too: it would stay in the accumulator and stop physics for good
    impl.frameForces.clear(); // they last no time
    impl.sync(kStep);         // paused: bodies still follow edits, nothing simulates
    return;
  }
  impl.accumulator = std::min(impl.accumulator + deltaTime, kStep * kMaxStepsPerUpdate);
  int steps = 0;
  for (float left = impl.accumulator; left >= kStep; left -= kStep)
    ++steps;
  const float seconds = std::min(deltaTime, kStep * kMaxStepsPerUpdate);
  for (Impl::Force &force : impl.frameForces) {
    force.amount *= seconds;
    impl.stepForces.push_back(force);
  }
  impl.frameForces.clear();
  bool stepped = false;
  while (impl.accumulator >= kStep) {
    stepped = true;
    impl.accumulator -= kStep;
    ++impl.step;
    impl.simulating = true;
    impl.sync(kStep);
    impl.simulating = false;
    impl.updateCharacters(kStep);
    impl.applyForces(steps);
    impl.system->Update(kStep, 1, impl.tempAllocator.get(), impl.jobSystem.get());
    impl.breakJoints(kStep);
    impl.writeBack();
  }
  if (stepped)
    impl.stepForces.clear();
  if (impl.interpolation)
    impl.interpolate(impl.accumulator / kStep);
  impl.contactCollector.collect(
      impl.system->GetBodyInterface(), stepped,
      [&impl](Entity entity, JPH::BodyID id) { return impl.hasBody(entity, id); }, impl.contacts, impl.contactEnds);
}

void PhysicsSystem::setInterpolation(bool on) {
  if (m_impl->interpolation && !on)
    m_impl->interpolate(1.0f); // show the last step now, not a pose between steps until the next one
  m_impl->interpolation = on;
}

bool PhysicsSystem::interpolation() const { return m_impl->interpolation; }

void PhysicsSystem::syncBodies() { m_impl->sync(kStep); }

void PhysicsSystem::reset() {
  m_impl->removeAll();
  m_impl->accumulator = 0.0f;
  m_impl->frameForces.clear();
  m_impl->stepForces.clear();
  m_impl->refused.clear();
  m_impl->contacts.clear();
  m_impl->contactEnds.clear();
  m_impl->jointBreaks.clear();
  m_impl->contactCollector.clear();
  m_impl->following.clear();
  m_impl->companions.clear();
}

glm::vec3 PhysicsSystem::getGravity() const { return toGlm(m_impl->system->GetGravity()); }
void PhysicsSystem::setGravity(const glm::vec3 &gravity) {
  if (isFinite(gravity))
    m_impl->system->SetGravity(toJolt(gravity));
  else if (m_impl->refused[-1].insert("gravity").second) // no entity's
    LOG_W("[Physics] Ignored a gravity that is not finite (%g, %g, %g)", gravity.x, gravity.y, gravity.z);
}

glm::vec3 PhysicsSystem::getLinearVelocity(Entity entity) const {
  if (const auto *record = m_impl->dynamicBody(entity))
    return toGlm(m_impl->system->GetBodyInterface().GetLinearVelocity(record->id));
  const auto it = m_impl->pending.find(entity);
  return it != m_impl->pending.end() && it->second.linear ? *it->second.linear : glm::vec3(0.0f);
}

void PhysicsSystem::setLinearVelocity(Entity entity, const glm::vec3 &velocity) {
  if (!m_impl->usable(entity, "velocity", velocity))
    return;
  if (const auto *record = m_impl->dynamicBody(entity)) {
    m_impl->system->GetBodyInterface().SetLinearVelocity(record->id, toJolt(velocity));
  } else if (auto *pending = m_impl->pendingFor(entity)) {
    pending->linear = velocity;
    pending->impulse = glm::vec3(0.0f); // the velocity replaces what an earlier impulse would have added
    pending->impulsesAt.clear();
  }
}

glm::vec3 PhysicsSystem::getAngularVelocity(Entity entity) const {
  if (const auto *record = m_impl->dynamicBody(entity))
    return toGlm(m_impl->system->GetBodyInterface().GetAngularVelocity(record->id));
  const auto it = m_impl->pending.find(entity);
  return it != m_impl->pending.end() && it->second.angular ? *it->second.angular : glm::vec3(0.0f);
}

void PhysicsSystem::stopCharacter(Entity entity) {
  const auto it = m_impl->characters.find(entity);
  if (it != m_impl->characters.end()) {
    it->second.character->SetLinearVelocity(JPH::Vec3::sZero());
    it->second.launch.reset();
  }
  if (CharacterController *controller = m_impl->componentManager.tryGet<CharacterController>(entity))
    controller->velocity = glm::vec3(0.0f);
}

void PhysicsSystem::launchCharacter(Entity entity, float speed) {
  const auto it = m_impl->characters.find(entity);
  if (it != m_impl->characters.end() && m_impl->usable(entity, "launch speed", glm::vec3(speed)))
    it->second.launch = speed;
}

void PhysicsSystem::setAngularVelocity(Entity entity, const glm::vec3 &velocity) {
  if (!m_impl->usable(entity, "angular velocity", velocity))
    return;
  if (const auto *record = m_impl->dynamicBody(entity))
    m_impl->system->GetBodyInterface().SetAngularVelocity(record->id, toJolt(velocity));
  else if (auto *pending = m_impl->pendingFor(entity)) {
    pending->angular = velocity;
    pending->angularImpulse = glm::vec3(0.0f); // as for the linear velocity: it replaces an earlier angular impulse
  }
}

void PhysicsSystem::addImpulse(Entity entity, const glm::vec3 &impulse) {
  if (!m_impl->usable(entity, "impulse", impulse))
    return;
  if (const auto *record = m_impl->dynamicBody(entity))
    m_impl->system->GetBodyInterface().AddImpulse(record->id, toJolt(impulse));
  else if (auto *pending = m_impl->pendingFor(entity))
    pending->impulse += impulse;
}

void PhysicsSystem::addForce(Entity entity, const glm::vec3 &force) {
  if (!m_impl->usable(entity, "force", force))
    return;
  m_impl->addForce(entity, Impl::Force::Kind::Center, force);
}

void PhysicsSystem::addTorque(Entity entity, const glm::vec3 &torque) {
  if (!m_impl->usable(entity, "torque", torque))
    return;
  m_impl->addForce(entity, Impl::Force::Kind::Torque, torque);
}

void PhysicsSystem::addAngularImpulse(Entity entity, const glm::vec3 &impulse) {
  if (!m_impl->usable(entity, "angular impulse", impulse))
    return;
  if (const auto *record = m_impl->dynamicBody(entity))
    m_impl->system->GetBodyInterface().AddAngularImpulse(record->id, toJolt(impulse));
  else if (auto *pending = m_impl->pendingFor(entity))
    pending->angularImpulse += impulse;
}

void PhysicsSystem::addImpulseAt(Entity entity, const glm::vec3 &impulse, const glm::vec3 &worldPoint) {
  if (!m_impl->usable(entity, "impulse", impulse) || !m_impl->usable(entity, "impulse's point", worldPoint))
    return;
  if (const auto *record = m_impl->dynamicBody(entity)) {
    JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
    bodyInterface.AddImpulse(record->id, toJolt(impulse),
                             bodyInterface.GetPosition(record->id) + toJolt(m_impl->offsetOf(entity, worldPoint)));
  } else if (auto *pending = m_impl->pendingFor(entity))
    pending->impulsesAt.emplace_back(impulse, worldPoint);
}

void PhysicsSystem::addForceAt(Entity entity, const glm::vec3 &force, const glm::vec3 &worldPoint) {
  if (!m_impl->usable(entity, "force", force) || !m_impl->usable(entity, "force's point", worldPoint))
    return;
  m_impl->addForce(entity, Impl::Force::Kind::AtPoint, force, m_impl->offsetOf(entity, worldPoint));
}

std::optional<RayHit> PhysicsSystem::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                             const std::function<bool(Entity)> &accept, uint32_t layerMask) const {
  QueryOptions options;
  options.accept = accept;
  options.layerMask = layerMask;
  return raycast(origin, direction, maxDistance, options);
}

std::optional<RayHit> PhysicsSystem::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                             const QueryOptions &options) const {
  if (glm::length(direction) <= 0.0f || maxDistance <= 0.0f)
    return std::nullopt;
  const glm::vec3 dir = glm::normalize(direction);
  const JPH::RRayCast ray(JPH::RVec3(toJolt(origin)), toJolt(dir * maxDistance));

  const std::function<bool(const JPH::Body &)> isCharacter = [this](const JPH::Body &body) {
    return m_impl->isCharacter(body);
  };
  const QueryFilter filter(options, isCharacter);

  JPH::RayCastResult hit;
  const LayerMaskFilter layerFilter(options.layerMask);
  if (!m_impl->system->GetNarrowPhaseQuery().CastRay(ray, hit, {}, layerFilter, filter))
    return std::nullopt;
  JPH::BodyLockRead lock(m_impl->system->GetBodyLockInterface(), hit.mBodyID);
  if (!lock.Succeeded())
    return std::nullopt;
  const JPH::Body &body = lock.GetBody();
  const JPH::RVec3 point = ray.GetPointOnRay(hit.mFraction);
  return RayHit{static_cast<Entity>(body.GetUserData()), hit.mFraction * maxDistance, toGlm(JPH::Vec3(point)),
                toGlm(body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point))};
}

void PhysicsSystem::raycastGroup(const glm::vec3 *origins, size_t count, const glm::vec3 &direction, float maxDistance,
                                 const QueryOptions &options, std::optional<RayHit> *hits) const {
  std::fill(hits, hits + count, std::nullopt);
  if (count == 0 || glm::length(direction) <= 0.0f || maxDistance <= 0.0f)
    return;
  const JPH::Vec3 along = toJolt(glm::normalize(direction) * maxDistance);

  // What every thread would write to is what makes them wait: the locks (the broad phase's is taken once for the group,
  // the bodies' are not needed) and the count of references to a shape, which is therefore not copied
  JPH::AABox box;
  for (size_t i = 0; i < count; ++i) {
    box.Encapsulate(toJolt(origins[i]));
    box.Encapsulate(toJolt(origins[i]) + along);
  }
  box.ExpandBy(JPH::Vec3::sReplicate(0.01f));
  struct Near final : public JPH::CollideShapeBodyCollector {
    JPH::StaticArray<JPH::BodyID, 32> bodies;
    bool full = false;
    void AddHit(const JPH::BodyID &body) override {
      if (bodies.size() < bodies.capacity())
        bodies.push_back(body);
      else
        full = true;
    }
  } near;
  const LayerMaskFilter layerFilter(options.layerMask);
  m_impl->system->GetBroadPhaseQuery().CollideAABox(box, near, {}, layerFilter);
  if (near.full) { // a heap of bodies: one by one
    for (size_t i = 0; i < count; ++i)
      hits[i] = raycast(origins[i], direction, maxDistance, options);
    return;
  }

  const std::function<bool(const JPH::Body &)> isCharacter = [this](const JPH::Body &body) {
    return m_impl->isCharacter(body);
  };
  const QueryFilter filter(options, isCharacter);
  const JPH::BodyLockInterface &bodies = m_impl->system->GetBodyLockInterfaceNoLock();
  std::array<JPH::RayCastResult, 8> results;
  for (size_t first = 0; first < count; first += results.size()) {
    const size_t group = std::min(count - first, results.size());
    std::array<const JPH::Body *, 8> found{};
    results.fill(JPH::RayCastResult());
    for (const JPH::BodyID id : near.bodies) {
      const JPH::Body *body = bodies.TryGetBody(id);
      if (!body || !body->IsInBroadPhase() || !filter.ShouldCollideLocked(*body))
        continue;
      const JPH::Mat44 toBody = body->GetInverseCenterOfMassTransform();
      for (size_t i = 0; i < group; ++i) {
        const JPH::RayCast ray{toBody * toJolt(origins[first + i]), toBody.Multiply3x3(along)};
        if (body->GetShape()->CastRay(ray, JPH::SubShapeIDCreator(), results[i]))
          found[i] = body;
      }
    }
    for (size_t i = 0; i < group; ++i) {
      if (!found[i])
        continue;
      const JPH::RayCastResult &hit = results[i];
      const JPH::Vec3 point = toJolt(origins[first + i]) + along * hit.mFraction;
      hits[first + i] = RayHit{static_cast<Entity>(found[i]->GetUserData()), hit.mFraction * maxDistance, toGlm(point),
                               toGlm(found[i]->GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point))};
    }
  }
}

std::vector<Entity> PhysicsSystem::overlapSphere(const glm::vec3 &center, float radius,
                                                 const QueryOptions &options) const {
  const JPH::SphereShape shape(std::max(radius, 0.001f));
  return m_impl->overlapping(shape, center, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), options);
}

std::vector<Entity> PhysicsSystem::overlapBox(const glm::vec3 &center, const glm::vec3 &halfExtents,
                                              const glm::vec3 &rotation, const QueryOptions &options) const {
  const glm::vec3 half = glm::max(glm::abs(halfExtents), glm::vec3(0.001f));
  const JPH::BoxShape shape(toJolt(half), 0.0f); // no rounding: the box is exactly the size asked for
  return m_impl->overlapping(shape, center, rotationOf(rotation), options);
}

namespace {
// Unit quaternion that turns +Y onto `axis` (identity when `axis` has zero length)
glm::quat alignUpTo(const glm::vec3 &axis) {
  const float len = glm::length(axis);
  if (len <= 1e-6f)
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  const glm::vec3 dir = axis / len;
  const float d = glm::clamp(dir.y, -1.0f, 1.0f);
  if (d > 0.99999f)
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  if (d < -0.99999f)
    return glm::quat(0.0f, 1.0f, 0.0f, 0.0f); // 180 deg about +X
  const glm::vec3 cross = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), dir);
  return glm::normalize(glm::quat(1.0f + d, cross.x, cross.y, cross.z));
}
} // namespace

uint32_t PhysicsSystem::withoutRagdolls() const {
  return CollisionLayers::kAllLayers & ~(1u << m_impl->layers.resolve("ragdoll"));
}

std::vector<RayHit> PhysicsSystem::sweepCapsule(const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                                                const glm::vec3 &toStart, const glm::vec3 &toTip, float radius,
                                                const QueryOptions &options) const {
  const float r = std::max(radius, 0.001f);
  const glm::vec3 seg0 = fromTip - fromStart;
  const glm::vec3 seg1 = toTip - toStart;
  const float length0 = glm::length(seg0), length1 = glm::length(seg1);
  const float halfHeight = 0.25f * (length0 + length1);
  const bool useCapsule = halfHeight > 1e-4f;

  glm::quat q0 = alignUpTo(seg0);
  glm::quat q1 = alignUpTo(seg1);
  if (length0 <= 1e-6f)
    q0 = q1;
  else if (length1 <= 1e-6f)
    q1 = q0;
  if (glm::dot(q0, q1) < 0.0f)
    q1 = -q1;

  // The capsule's middle at step `s` of the frame: the blade's base slides straight from where it was to where it is
  // and its direction turns by the shortest arc, so a blade swung about its base keeps the base in place and the tip on
  // its circle. (A turn of 180 degrees or more in one frame has no shortest arc: it goes the way the endpoints say.)
  auto centerAt = [&](float s, glm::quat &rotation) {
    rotation = glm::normalize(glm::slerp(q0, q1, s));
    const glm::vec3 base = glm::mix(fromStart, toStart, s);
    const float length = glm::mix(length0, length1, s);
    return base + rotation * glm::vec3(0.0f, 0.5f * length, 0.0f);
  };

  // Jolt's CastShape sweeps linearly at a fixed rotation; when a swing turns the blade through a wide arc in one
  // frame, splitting the turn into small chords covers the fan without gaps
  const float angle = 2.0f * std::acos(glm::clamp(std::abs(glm::dot(q0, q1)), 0.0f, 1.0f));
  const float tipArc = angle * halfHeight * 2.0f; // the tip is a whole blade length from the base
  const int steps = useCapsule ? std::clamp(static_cast<int>(std::ceil(tipArc / std::max(r, 0.05f))), 1, 12) : 1;

  const JPH::CapsuleShape capsule(std::max(halfHeight, 0.001f), r);
  const JPH::SphereShape sphere(r);
  const JPH::Shape &shape =
      useCapsule ? static_cast<const JPH::Shape &>(capsule) : static_cast<const JPH::Shape &>(sphere);

  const std::function<bool(const JPH::Body &)> isCharacterBody = [this](const JPH::Body &body) {
    return m_impl->isCharacter(body);
  };
  const QueryFilter filter(options, isCharacterBody);
  const LayerMaskFilter layerFilter(options.layerMask);
  JPH::ShapeCastSettings castSettings;
  castSettings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);

  struct BestHit {
    float order = 2.0f;
    RayHit hit{};
  };
  std::unordered_map<Entity, BestHit> best;
  const float totalTravel = glm::length(toStart - fromStart) + tipArc;

  auto recordHit = [&](Entity entity, float order, const JPH::Vec3 &contact, const JPH::Vec3 &axis) {
    auto it = best.find(entity);
    if (it != best.end() && order >= it->second.order)
      return;
    const float axisLen = axis.Length();
    const glm::vec3 normal = axisLen > 1e-6f ? toGlm(-axis / axisLen) : glm::vec3(0.0f, 1.0f, 0.0f);
    best[entity] = BestHit{order, RayHit{entity, order * totalTravel, toGlm(contact), normal}};
  };

  for (int i = 0; i < steps; ++i) {
    const float s0 = static_cast<float>(i) / static_cast<float>(steps);
    const float s1 = static_cast<float>(i + 1) / static_cast<float>(steps);
    glm::quat startRotation, endRotation;
    const glm::vec3 p0 = centerAt(s0, startRotation);
    const glm::vec3 p1 = centerAt(s1, endRotation);
    const glm::vec3 delta = p1 - p0;
    const glm::quat qm = glm::normalize(glm::slerp(q0, q1, 0.5f * (s0 + s1)));
    const JPH::RMat44 startTransform = JPH::RMat44::sRotationTranslation(toJolt(qm), JPH::RVec3(toJolt(p0)));

    if (glm::dot(delta, delta) < 1e-10f) {
      JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
      m_impl->system->GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), startTransform,
                                                         JPH::CollideShapeSettings(), JPH::RVec3::sZero(), collector,
                                                         {}, layerFilter, filter);
      for (const JPH::CollideShapeResult &hit : collector.mHits) {
        JPH::BodyLockRead lock(m_impl->system->GetBodyLockInterface(), hit.mBodyID2);
        if (!lock.Succeeded())
          continue;
        recordHit(static_cast<Entity>(lock.GetBody().GetUserData()), s0, hit.mContactPointOn2, hit.mPenetrationAxis);
      }
    } else {
      const JPH::RShapeCast cast =
          JPH::RShapeCast::sFromWorldTransform(&shape, JPH::Vec3::sReplicate(1.0f), startTransform, toJolt(delta));
      JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector;
      m_impl->system->GetNarrowPhaseQuery().CastShape(cast, castSettings, JPH::RVec3::sZero(), collector, {},
                                                      layerFilter, filter);
      for (const JPH::ShapeCastResult &hit : collector.mHits) {
        JPH::BodyLockRead lock(m_impl->system->GetBodyLockInterface(), hit.mBodyID2);
        if (!lock.Succeeded())
          continue;
        const float order = (static_cast<float>(i) + std::clamp(hit.mFraction, 0.0f, 1.0f)) / static_cast<float>(steps);
        recordHit(static_cast<Entity>(lock.GetBody().GetUserData()), order, hit.mContactPointOn2, hit.mPenetrationAxis);
      }
    }
  }

  std::vector<std::pair<float, RayHit>> ordered;
  ordered.reserve(best.size());
  for (auto &[entity, entry] : best)
    ordered.emplace_back(entry.order, entry.hit);
  std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) {
    return a.first != b.first ? a.first < b.first : a.second.entity < b.second.entity;
  });

  std::vector<RayHit> results;
  results.reserve(ordered.size());
  for (auto &[order, hit] : ordered)
    results.push_back(hit);
  return results;
}

bool PhysicsSystem::isCapsuleBlocked(const glm::vec3 &base, float height, float radius) const {
  radius = std::max(radius, 0.01f);
  const float halfCylinder = std::max(height * 0.5f - radius, 0.01f);

  // Only what stays put and blocks (not a character standing there)
  class Filter final : public JPH::BodyFilter {
  public:
    explicit Filter(const Impl &impl) : m_impl(impl) {}
    bool ShouldCollideLocked(const JPH::Body &body) const override {
      return body.GetMotionType() != JPH::EMotionType::Dynamic && !body.IsSensor() && !m_impl.isCharacter(body);
    }

  private:
    const Impl &m_impl;
  } filter(*m_impl);

  const JPH::CapsuleShape shape(halfCylinder, radius);
  const glm::vec3 middle = base + glm::vec3(0.0f, halfCylinder + radius, 0.0f);
  JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> collector;
  m_impl->system->GetNarrowPhaseQuery().CollideShape(
      &shape, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(JPH::RVec3(toJolt(middle))),
      JPH::CollideShapeSettings(), JPH::RVec3::sZero(), collector, {}, {}, filter);
  return collector.HadHit();
}

std::unique_ptr<PhysicsSystem::PreparedShapes> PhysicsSystem::prepareShapes(const std::vector<ShapeRequest> &requests) {
  std::unique_ptr<PreparedShapes> prepared(new PreparedShapes());
  PreparedShapes::Work &work = *prepared->m_work;
  std::unordered_map<uint64_t, std::shared_ptr<const PreparedShapes::Work::Geometry>> geometries;
  std::unordered_set<ShapeKey, ShapeKeyHash> asked;
  for (const ShapeRequest &request : requests) {
    if (request.shape != BodyShape::ConvexHull && request.shape != BodyShape::Mesh)
      continue;
    const Mesh &mesh = m_impl->resourceSystem.getMesh(request.mesh);
    const ShapeKey key{mesh.collisionId(), request.shape, request.scale};
    if (key.collision == 0 || mesh.getCollisionVertices().empty() || !asked.insert(key).second)
      continue;
    if (const auto known = m_impl->modelShapes.find(key); known != m_impl->modelShapes.end()) {
      known->second.lastUse = m_impl->syncs; // wanted again: it stays
      continue;
    }
    auto &geometry = geometries[key.collision];
    if (!geometry)
      geometry = std::make_shared<const PreparedShapes::Work::Geometry>(
          PreparedShapes::Work::Geometry{mesh.getCollisionVertices(), mesh.getCollisionIndices()});
    work.items.push_back({key, geometry, nullptr});
  }
  if (work.items.empty())
    return nullptr;
  const size_t threads =
      std::min<size_t>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u), work.items.size());
  for (size_t i = 0; i < threads; ++i)
    prepared->m_threads.push_back(std::async(std::launch::async, [work = prepared->m_work] {
      for (size_t each = work->next++; each < work->items.size() && !work->cancelled; each = work->next++) {
        PreparedShapes::Work::Item &item = work->items[each];
        // One that fails is built where it is used, like those nobody prepared
        item.shape = Guarded::read(
            "a model's shape",
            [&] {
              const auto result =
                  buildModelShape(item.key.shape, item.geometry->vertices, item.geometry->indices, item.key.scale);
              return result.HasError() ? JPH::ShapeRefC() : JPH::ShapeRefC(result.Get());
            },
            JPH::ShapeRefC());
      }
    }));
  return prepared;
}

void PhysicsSystem::adoptShapes(PreparedShapes &prepared) {
  for (std::future<void> &thread : prepared.m_threads)
    if (thread.valid())
      thread.get();
  for (PreparedShapes::Work::Item &item : prepared.m_work->items)
    if (item.shape)
      m_impl->modelShapes.try_emplace(item.key, Impl::ModelShape{std::move(item.shape), m_impl->syncs});
  prepared.m_work->items.clear();
}

size_t PhysicsSystem::shapeBuildCount() const { return m_impl->shapesBuilt; }
size_t PhysicsSystem::sharedShapeCount() const { return m_impl->modelShapes.size(); }

void PhysicsSystem::collectTriangles(const glm::vec3 &min, const glm::vec3 &max, std::vector<glm::vec3> &vertices,
                                     std::vector<int> &indices) const {
  // The same bodies as isCapsuleBlocked: what stays put and blocks
  class Filter final : public JPH::BodyFilter {
  public:
    explicit Filter(const Impl &impl) : m_impl(impl) {}
    bool ShouldCollideLocked(const JPH::Body &body) const override {
      return body.GetMotionType() != JPH::EMotionType::Dynamic && !body.IsSensor() && !m_impl.isCharacter(body);
    }

  private:
    const Impl &m_impl;
  } filter(*m_impl);

  const JPH::AABox box(toJolt(glm::min(min, max)), toJolt(glm::max(min, max)));
  JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> collector;
  m_impl->system->GetNarrowPhaseQuery().CollectTransformedShapes(box, collector, {}, {}, filter);

  // Vertices come relative to the base offset: the box's middle keeps them precise far from the origin
  const JPH::RVec3 base = box.GetCenter();
  constexpr int kBatch = 64;
  JPH::Float3 batch[kBatch * 3];
  for (const JPH::TransformedShape &shape : collector.mHits) {
    JPH::Shape::GetTrianglesContext context;
    shape.GetTrianglesStart(context, box, base);
    while (const int count = shape.GetTrianglesNext(context, kBatch, batch)) {
      const int first = static_cast<int>(vertices.size());
      for (int i = 0; i < count * 3; ++i)
        vertices.push_back(toGlm(JPH::Vec3(batch[i])) + toGlm(JPH::Vec3(base)));
      for (int i = 0; i < count * 3; ++i)
        indices.push_back(first + i);
    }
  }
}

bool PhysicsSystem::getStaticBounds(glm::vec3 &min, glm::vec3 &max) const {
  JPH::AABox bounds;
  const JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
  for (const auto &[entity, record] : m_impl->bodies)
    if (record.settings.type == BodyType::Static && !record.settings.sensor)
      bounds.Encapsulate(bodyInterface.GetTransformedShape(record.id).GetWorldSpaceBounds());
  for (const auto &[entity, record] : m_impl->terrains)
    bounds.Encapsulate(bodyInterface.GetTransformedShape(record.id).GetWorldSpaceBounds());
  if (!bounds.IsValid())
    return false;
  min = toGlm(bounds.mMin);
  max = toGlm(bounds.mMax);
  return true;
}

const std::vector<PhysicsContact> &PhysicsSystem::getContacts() const { return m_impl->contacts; }
const std::vector<PhysicsContactEnd> &PhysicsSystem::getContactEnds() const { return m_impl->contactEnds; }

size_t PhysicsSystem::getBodyCount() const { return m_impl->bodies.size(); }

size_t PhysicsSystem::getTotalBodyCount() const { return m_impl->system->GetNumBodies(); }

void PhysicsSystem::setCharacterEnabled(Entity entity, bool enabled) {
  Impl &impl = *m_impl;
  if (enabled) {
    impl.disabledCharacters.erase(entity);
    return;
  }
  impl.disabledCharacters.insert(entity);
  impl.characters.erase(entity); // its body leaves the world with it
  if (CharacterController *controller = impl.componentManager.tryGet<CharacterController>(entity)) {
    controller->onGround = false;
    controller->velocity = glm::vec3(0.0f);
  }
}

void PhysicsSystem::setCharacterCarried(Entity entity, bool carried, const std::optional<glm::vec3> &walking) {
  if (carried)
    m_impl->carriedCharacters[entity] = walking;
  else
    m_impl->carriedCharacters.erase(entity);
}

void PhysicsSystem::setCharacterFollow(Entity entity, const std::optional<CharacterFollow> &follow) {
  if (follow)
    m_impl->following[entity] = *follow;
  else
    m_impl->following.erase(entity);
}

void PhysicsSystem::setCompanions(Entity a, Entity b, bool companions) {
  if (companions) {
    m_impl->companions[a] = b;
    m_impl->companions[b] = a;
  } else {
    m_impl->companions.erase(a);
    m_impl->companions.erase(b);
  }
}

bool PhysicsSystem::isCharacterEnabled(Entity entity) const { return m_impl->disabledCharacters.count(entity) == 0; }

int PhysicsSystem::createRagdoll(Entity owner, const std::vector<RagdollBody> &bodies, const glm::vec3 &velocity) {
  Impl &impl = *m_impl;
  if (bodies.empty())
    return 0;
  JPH::BodyInterface &bodyInterface = impl.system->GetBodyInterface();
  Impl::RagdollRecord record;
  record.owner = owner;
  record.specs = bodies;
  const JPH::ObjectLayer layer = Layers::objectLayer(impl.layers.resolve("ragdoll"), true);
  const bool carries = impl.usable(owner, "ragdoll velocity", velocity);

  // Which pieces collide with each other: all but a piece and the one it hangs from, two hanging from the same one (the
  // thighs at the hips, the arms and the head at the chest), and two that start deep in each other (more than half
  // the thinner one's radius), which would fly apart. So an arm stops at the chest and a leg at the other leg.
  const size_t count = bodies.size();
  record.apart.assign(count * count, false);
  JPH::Ref<JPH::GroupFilterTable> groups = new JPH::GroupFilterTable(static_cast<JPH::uint>(count));
  for (size_t i = 0; i < count; ++i)
    for (size_t j = i + 1; j < count; ++j) {
      const RagdollBody &a = bodies[i], &b = bodies[j];
      const bool joined = a.parent == static_cast<int>(j) || b.parent == static_cast<int>(i);
      const bool siblings = a.parent >= 0 && a.parent == b.parent;
      glm::vec3 a0, a1, b0, b1;
      ragdollSegment(a, a0, a1);
      ragdollSegment(b, b0, b1);
      const float ra = std::max(a.radius, 0.01f), rb = std::max(b.radius, 0.01f); // as the capsules are made
      const float depth = ra + rb - segmentDistance(a0, a1, b0, b1);
      if (joined || siblings || depth > 0.5f * std::min(ra, rb)) {
        groups->DisableCollision(static_cast<JPH::CollisionGroup::SubGroupID>(i),
                                 static_cast<JPH::CollisionGroup::SubGroupID>(j));
        record.apart[i * count + j] = record.apart[j * count + i] = true;
      }
    }

  // Its pieces do not touch the owner's other bodies (see OnContactValidate); undone by removeRagdoll, a failure's too
  impl.contactCollector.ignorePair(owner, owner);
  // The group of its pieces: this ragdoll's own number, so two of one owner (or a reused entity number) never share one
  const int ragdollId = impl.nextRagdoll++;
  auto fail = [&]() {
    impl.removeRagdoll(record);
    return 0;
  };
  for (const RagdollBody &spec : bodies) {
    JPH::ShapeSettings::ShapeResult capsule =
        JPH::CapsuleShapeSettings(std::max(spec.halfHeight, 0.005f), std::max(spec.radius, 0.01f)).Create();
    if (capsule.HasError())
      return fail();
    JPH::ShapeSettings::ShapeResult shape =
        JPH::RotatedTranslatedShapeSettings(toJolt(spec.shapeCenter), toJolt(spec.shapeRotation), capsule.Get())
            .Create();
    if (shape.HasError())
      return fail();
    JPH::BodyCreationSettings settings(shape.Get(), JPH::RVec3(toJolt(spec.position)), toJolt(spec.rotation),
                                       JPH::EMotionType::Dynamic, layer);
    settings.mUserData = static_cast<JPH::uint64>(static_cast<uint32_t>(owner)) | kRagdollMark;
    settings.mCollisionGroup = JPH::CollisionGroup(groups, static_cast<JPH::CollisionGroup::GroupID>(ragdollId),
                                                   static_cast<JPH::CollisionGroup::SubGroupID>(&spec - bodies.data()));
    settings.mFriction = 0.8f;
    settings.mRestitution = 0.0f;
    settings.mLinearDamping = 0.05f;
    settings.mAngularDamping = 0.3f;
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    settings.mMassPropertiesOverride.mMass = std::max(spec.mass, 0.01f);
    settings.mNumPositionStepsOverride = 6; // jointed bodies settle better with more of them
    settings.mNumVelocityStepsOverride = 12;
    const JPH::BodyID id = bodyInterface.CreateAndAddBody(settings, JPH::EActivation::Activate);
    if (id.IsInvalid())
      return fail();
    record.ids.push_back(id);
    if (carries)
      bodyInterface.SetLinearVelocity(id, toJolt(velocity));
  }

  record.constraints.resize(bodies.size());
  record.hingeLimits.assign(bodies.size(), {0.0f, 0.0f});
  for (size_t i = 0; i < bodies.size(); ++i) {
    const RagdollBody &spec = bodies[i];
    if (spec.parent < 0 || spec.parent >= static_cast<int>(i))
      continue;
    const JPH::Vec3 axis = toJolt(glm::normalize(spec.axis));
    const JPH::Vec3 normal = axis.GetNormalizedPerpendicular();
    JPH::Ref<JPH::TwoBodyConstraintSettings> settings;
    if (spec.joint == RagdollBody::Joint::Hinge) {
      auto *hinge = new JPH::HingeConstraintSettings();
      hinge->mSpace = JPH::EConstraintSpace::WorldSpace;
      hinge->mPoint1 = hinge->mPoint2 = JPH::RVec3(toJolt(spec.pivot));
      hinge->mHingeAxis1 = hinge->mHingeAxis2 = axis;
      hinge->mNormalAxis1 = hinge->mNormalAxis2 = normal;
      hinge->mLimitsMin = std::clamp(glm::radians(spec.twistMin), -JPH::JPH_PI, 0.0f);
      hinge->mLimitsMax = std::clamp(glm::radians(spec.twistMax), 0.0f, JPH::JPH_PI);
      hinge->mMaxFrictionTorque = 0.5f;
      record.hingeLimits[i] = {hinge->mLimitsMin, hinge->mLimitsMax};
      settings = hinge;
    } else {
      auto *swing = new JPH::SwingTwistConstraintSettings();
      swing->mSpace = JPH::EConstraintSpace::WorldSpace;
      swing->mPosition1 = swing->mPosition2 = JPH::RVec3(toJolt(spec.pivot));
      swing->mTwistAxis1 = swing->mTwistAxis2 = axis;
      swing->mPlaneAxis1 = swing->mPlaneAxis2 = normal;
      swing->mNormalHalfConeAngle = glm::radians(spec.swingNormal);
      swing->mPlaneHalfConeAngle = glm::radians(spec.swingPlane);
      swing->mTwistMinAngle = glm::radians(spec.twistMin);
      swing->mTwistMaxAngle = glm::radians(spec.twistMax);
      swing->mMaxFrictionTorque = 0.5f;
      settings = swing;
    }
    const JPH::BodyID ids[2] = {record.ids[static_cast<size_t>(spec.parent)], record.ids[i]};
    JPH::BodyLockMultiWrite lock(impl.system->GetBodyLockInterface(), ids, 2);
    if (!lock.GetBody(0) || !lock.GetBody(1))
      return fail();
    JPH::Ref<JPH::TwoBodyConstraint> constraint = settings->Create(*lock.GetBody(0), *lock.GetBody(1));
    if (!constraint)
      return fail();
    impl.system->AddConstraint(constraint);
    record.constraints[i] = constraint;
  }
  impl.ragdolls[ragdollId] = std::move(record);
  return ragdollId;
}

void PhysicsSystem::destroyRagdoll(int id) {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end())
    return;
  m_impl->removeRagdoll(it->second);
  m_impl->ragdolls.erase(it);
}

float PhysicsSystem::ragdollSelfOverlap(int id) const {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end())
    return 0.0f;
  const Impl::RagdollRecord &record = it->second;
  const JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
  const size_t count = record.ids.size();
  std::vector<glm::vec3> from(count), to(count);
  for (size_t i = 0; i < count; ++i) {
    RagdollBody now = record.specs[i];
    JPH::RVec3 position;
    JPH::Quat rotation;
    bodyInterface.GetPositionAndRotation(record.ids[i], position, rotation);
    now.position = toGlm(JPH::Vec3(position));
    now.rotation = toGlm(rotation);
    ragdollSegment(now, from[i], to[i]);
  }
  float worst = 0.0f;
  for (size_t i = 0; i < count; ++i)
    for (size_t j = i + 1; j < count; ++j)
      if (!record.apart[i * count + j])
        worst = std::max(worst, record.specs[i].radius + record.specs[j].radius -
                                    segmentDistance(from[i], to[i], from[j], to[j]));
  return worst;
}

bool PhysicsSystem::ragdollFrames(int id, std::vector<glm::mat4> &frames) const {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end())
    return false;
  const JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
  frames.resize(it->second.ids.size());
  for (size_t i = 0; i < frames.size(); ++i) {
    JPH::RVec3 position;
    JPH::Quat rotation;
    bodyInterface.GetPositionAndRotation(it->second.ids[i], position, rotation);
    frames[i] = glm::translate(glm::mat4(1.0f), toGlm(JPH::Vec3(position))) * glm::mat4_cast(toGlm(rotation));
  }
  return true;
}

std::vector<glm::vec3> PhysicsSystem::ragdollVelocities(int id) const {
  std::vector<glm::vec3> velocities;
  const auto it = m_impl->ragdolls.find(id);
  if (it != m_impl->ragdolls.end())
    for (JPH::BodyID body : it->second.ids)
      velocities.push_back(toGlm(m_impl->system->GetBodyInterface().GetLinearVelocity(body)));
  return velocities;
}

void PhysicsSystem::ragdollImpulse(int id, const glm::vec3 &impulse, const glm::vec3 &point) {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end() || it->second.ids.empty())
    return;
  const Impl::RagdollRecord &record = it->second;
  if (!m_impl->usable(record.owner, "ragdoll impulse", impulse) ||
      !m_impl->usable(record.owner, "ragdoll impulse's point", point))
    return;
  JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
  float total = 0.0f;
  size_t nearest = 0;
  float nearestDistance = 1e30f;
  for (size_t i = 0; i < record.ids.size(); ++i) {
    total += record.specs[i].mass;
    const glm::vec3 center = toGlm(JPH::Vec3(bodyInterface.GetCenterOfMassPosition(record.ids[i])));
    const float distance = glm::length(center - point);
    if (distance < nearestDistance) {
      nearestDistance = distance;
      nearest = i;
    }
  }
  bodyInterface.AddImpulse(record.ids[nearest], toJolt(impulse * 0.5f), JPH::RVec3(toJolt(point)));
  for (size_t i = 0; i < record.ids.size(); ++i)
    bodyInterface.AddImpulse(record.ids[i], toJolt(impulse * 0.5f * (record.specs[i].mass / total)));
}

float PhysicsSystem::ragdollLimitExcess(int id) const {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end())
    return 0.0f;
  float worst = 0.0f;
  const Impl::RagdollRecord &record = it->second;
  for (size_t i = 0; i < record.constraints.size(); ++i) {
    if (!record.constraints[i])
      continue;
    const RagdollBody &spec = record.specs[i];
    if (spec.joint == RagdollBody::Joint::Hinge) {
      const float angle = static_cast<const JPH::HingeConstraint &>(*record.constraints[i]).GetCurrentAngle();
      const auto [low, high] = record.hingeLimits[i];
      worst = std::max(worst, glm::degrees(std::max(low - angle, angle - high)));
    } else {
      JPH::Quat swing, twist;
      static_cast<const JPH::SwingTwistConstraint &>(*record.constraints[i])
          .GetRotationInConstraintSpace()
          .GetSwingTwist(swing, twist);
      const float twistAngle = glm::degrees(2.0f * std::atan2(twist.GetX(), twist.GetW()));
      worst = std::max(worst, std::max(spec.twistMin - twistAngle, twistAngle - spec.twistMax));
      const float about = glm::degrees(2.0f * std::atan2(swing.GetY(), swing.GetW())); // across the plane axis
      const float across = glm::degrees(2.0f * std::atan2(swing.GetZ(), swing.GetW()));
      const float ellipse = std::sqrt(std::pow(about / std::max(spec.swingPlane, 1.0f), 2.0f) +
                                      std::pow(across / std::max(spec.swingNormal, 1.0f), 2.0f));
      worst = std::max(worst, (ellipse - 1.0f) * std::max(spec.swingPlane, spec.swingNormal));
    }
  }
  return worst;
}

bool PhysicsSystem::ragdollSane(int id, float maxDistance) const {
  const auto it = m_impl->ragdolls.find(id);
  if (it == m_impl->ragdolls.end())
    return false;
  const JPH::BodyInterface &bodyInterface = m_impl->system->GetBodyInterface();
  for (JPH::BodyID body : it->second.ids) {
    const JPH::Vec3 position(bodyInterface.GetPosition(body)), velocity = bodyInterface.GetLinearVelocity(body);
    if (!position.IsNaN() && !velocity.IsNaN() && position.Length() < maxDistance && velocity.Length() < 200.0f)
      continue;
    return false;
  }
  return true;
}

bool PhysicsSystem::isJointBroken(Entity entity) const {
  const auto it = m_impl->joints.find(entity);
  return it != m_impl->joints.end() && it->second.broken;
}

const std::vector<PhysicsJointBreak> &PhysicsSystem::getJointBreaks() const { return m_impl->jointBreaks; }

void PhysicsSystem::forgetJointBreak(Entity entity) {
  const auto it = m_impl->joints.find(entity);
  if (it != m_impl->joints.end())
    it->second.broken = false;
}

bool PhysicsSystem::isJointBuilt(Entity entity) const {
  const auto it = m_impl->joints.find(entity);
  return it != m_impl->joints.end() && it->second.constraint;
}

float PhysicsSystem::getJointAngle(Entity entity) const {
  const auto it = m_impl->joints.find(entity);
  if (it == m_impl->joints.end() || !it->second.constraint || it->second.built.type != JointType::Hinge)
    return 0.0f;
  return glm::degrees(static_cast<const JPH::HingeConstraint &>(*it->second.constraint).GetCurrentAngle());
}

float PhysicsSystem::getJointPosition(Entity entity) const {
  const auto it = m_impl->joints.find(entity);
  if (it == m_impl->joints.end() || !it->second.constraint || it->second.built.type != JointType::Slider)
    return 0.0f;
  return static_cast<const JPH::SliderConstraint &>(*it->second.constraint).GetCurrentPosition();
}
