// GameEntity: what it touches, hits and sees (the Collision box, the weapon hitbox, canSee). See gameEntity.h.

#include "engine/gameEntity.h"

#include "components/collision.h"
#include "components/model.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/logger.h"
#include "foundation/sortKey.h"
#include "rendering/resources/mesh.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
// The closest points of segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection 5.1.9); returns the squared
// distance between them
float closestBetweenSegments(const glm::vec3 &p1, const glm::vec3 &q1, const glm::vec3 &p2, const glm::vec3 &q2,
                             glm::vec3 &c1, glm::vec3 &c2) {
  const glm::vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
  const float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
  float s = 0.0f, t = 0.0f;
  if (a <= 1e-8f && e <= 1e-8f) {
    c1 = p1;
    c2 = p2;
    return glm::dot(c1 - c2, c1 - c2);
  }
  if (a <= 1e-8f) {
    t = glm::clamp(f / e, 0.0f, 1.0f);
  } else {
    const float c = glm::dot(d1, r);
    if (e <= 1e-8f) {
      s = glm::clamp(-c / a, 0.0f, 1.0f);
    } else {
      const float b = glm::dot(d1, d2), denom = a * e - b * b;
      s = denom > 1e-8f ? glm::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
      t = (b * s + f) / e;
      if (t < 0.0f) {
        t = 0.0f;
        s = glm::clamp(-c / a, 0.0f, 1.0f);
      } else if (t > 1.0f) {
        t = 1.0f;
        s = glm::clamp((b - c) / a, 0.0f, 1.0f);
      }
    }
  }
  c1 = p1 + d1 * s;
  c2 = p2 + d2 * t;
  return glm::dot(c1 - c2, c1 - c2);
}

// Replaces the hits on characters that have hurtboxes by hits on the bones the blade touched
void hurtboxHits(Engine &engine, std::vector<RayHit> &hits, const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                 const glm::vec3 &toStart, const glm::vec3 &toTip, float radius, const QueryOptions &query) {
  auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
  if (!ragdolls.anyHurtboxes())
    return;
  // Characters with hurtboxes are not hit by their character capsule (nor their limp bodies): by their bones' capsules
  std::vector<Entity> candidates;
  hits.erase(std::remove_if(hits.begin(), hits.end(),
                            [&](const RayHit &hit) {
                              if (!ragdolls.usesHurtboxes(hit.entity))
                                return false;
                              if (std::find(candidates.begin(), candidates.end(), hit.entity) == candidates.end())
                                candidates.push_back(hit.entity);
                              return true;
                            }),
             hits.end());
  // A limb can reach out of the character capsule: the characters near the swept blade are looked at too
  const glm::vec3 center = (fromStart + fromTip + toStart + toTip) * 0.25f;
  float reach = 0.0f;
  for (const glm::vec3 &corner : {fromStart, fromTip, toStart, toTip})
    reach = std::max(reach, glm::distance(center, corner));
  // (only when the hitbox hits characters at all: Hitbox::characters). A long body reaches further out of its capsule
  // than a limb does: the query then goes as far as where that one stands.
  if (query.characters)
    for (Entity entity :
         engine.physics().overlapSphere(center, ragdolls.hurtboxSearch(center, reach + radius, 0.6f), query))
      if (ragdolls.usesHurtboxes(entity) && std::find(candidates.begin(), candidates.end(), entity) == candidates.end())
        candidates.push_back(entity);
  if (candidates.empty())
    return;

  // The blade at steps between its two poses, close enough that it cannot skip over a limb
  const float moved = std::max(glm::distance(fromStart, toStart), glm::distance(fromTip, toTip));
  // (a step no longer than the blade's radius and a thin limb's together: nothing slips between two steps)
  const int steps = std::clamp(static_cast<int>(std::ceil(moved / std::max(radius + 0.03f, 0.02f))), 1, 128);
  std::vector<RagdollSystem::HurtCapsule> capsules;
  for (Entity entity : candidates) {
    if (!ragdolls.hurtCapsules(entity, capsules))
      continue;
    bool found = false;
    for (int step = 0; step <= steps && !found; ++step) {
      const float t = static_cast<float>(step) / static_cast<float>(steps);
      const glm::vec3 start = glm::mix(fromStart, toStart, t), tip = glm::mix(fromTip, toTip, t);
      // The deepest bone at the first step that touches one
      float deepest = 0.0f;
      for (const RagdollSystem::HurtCapsule &capsule : capsules) {
        glm::vec3 onBlade, onBone;
        const float distance = std::sqrt(closestBetweenSegments(start, tip, capsule.a, capsule.b, onBlade, onBone));
        const float depth = radius + capsule.radius - distance;
        if (depth < 0.0f || (found && depth <= deepest))
          continue;
        RayHit hit;
        hit.entity = entity;
        hit.distance = t * moved;
        const glm::vec3 away = onBlade - onBone;
        hit.normal = glm::length(away) > 1e-5f ? glm::normalize(away) : glm::vec3(0.0f, 1.0f, 0.0f);
        hit.point = onBone + hit.normal * capsule.radius;
        hit.part = capsule.bone;
        if (found)
          hits.back() = hit;
        else
          hits.push_back(hit);
        found = true;
        deepest = depth;
      }
    }
  }
}
} // namespace

void GameEntity::fitCollision(float fit, bool isStatic) {
  if (!m_engine)
    return;
  const Model *model = m_engine->tryGet<Model>(m_id);
  const Transform *transform = m_engine->tryGet<Transform>(m_id);
  if (!model || !transform) {
    LOG_W("[Entity] fitCollision: m_id %d needs a Model and a Transform", m_id);
    return;
  }
  const Mesh &mesh = system<ResourceSystem>().getMesh(model->meshHandle);
  Transform unmoved = *transform;
  unmoved.position = glm::vec3(0.0f); // the box is relative to the Transform's position
  const glm::mat4 matrix = system<TransformSystem>().calculateModelMatrix(unmoved);

  // The eight corners of the model's box, rotated and scaled, then boxed again along the world axes
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  glm::vec3 boxMin(std::numeric_limits<float>::max()), boxMax(-std::numeric_limits<float>::max());
  for (int corner = 0; corner < 8; ++corner) {
    const glm::vec3 local(corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z);
    const glm::vec3 world = glm::vec3(matrix * glm::vec4(local, 1.0f));
    boxMin = glm::min(boxMin, world);
    boxMax = glm::max(boxMax, world);
  }
  const glm::vec3 center = (boxMin + boxMax) * 0.5f, half = (boxMax - boxMin) * 0.5f * fit;

  Collision &collision =
      m_engine->has<Collision>(m_id) ? m_engine->get<Collision>(m_id) : m_engine->addComponent<Collision>(m_id);
  collision.min = center - half;
  collision.max = center + half;
  collision.isStatic = isStatic;
}

bool GameEntity::isTouching(const GameEntity &other) const {
  return m_engine && other.m_engine &&
         system<CollisionSystem>().overlaps(m_id, other.m_id, m_engine->getComponentManager());
}

bool GameEntity::canSee(const GameEntity &target, const SightOptions &options) const {
  if (!m_engine || !target.m_engine)
    return false;
  const Transform *from = m_engine->tryGet<Transform>(m_id);
  const Transform *to = m_engine->tryGet<Transform>(target.m_id);
  if (!from || !to || m_id == target.m_id)
    return false;
  const glm::vec3 eye = from->position + glm::vec3(0.0f, options.eyeHeight, 0.0f);
  const glm::vec3 facing = forward();
  const glm::vec3 toTarget = to->position - eye;
  const float distance = glm::length(toTarget);

  bool seen = false;
  if (distance <= options.range) {
    // The angle is measured on the ground: looking up at a balcony does not take it out of the field of view
    const glm::vec2 flat(toTarget.x, toTarget.z);
    const float flatLength = glm::length(flat);
    const float halfAngle = glm::radians(glm::clamp(options.angle, 0.0f, 360.0f) * 0.5f);
    const bool inView =
        flatLength < 1e-4f || glm::dot(glm::vec2(facing.x, facing.z), flat / flatLength) >= std::cos(halfAngle);
    if (inView) {
      QueryOptions query;
      query.ignore = {m_id, target.m_id};
      query.accept = [engine = m_engine](Entity entity) {
        const RigidBody *body = engine->tryGet<RigidBody>(entity);
        return !body || !body->sensor; // a trigger zone does not block the view
      };
      const std::optional<RayHit> hit =
          distance > 1e-4f ? m_engine->physicsSystem().raycast(eye, toTarget / distance, distance, query)
                           : std::nullopt;
      seen = !hit || hit->distance >= distance - 0.01f;
    }
  }
  m_engine->navigationSystem().noteSight({m_id, eye, facing, options.range, options.angle, seen});
  return seen;
}

void GameEntity::fitHitbox() {
  if (!m_engine)
    return;
  const Model *model = m_engine->tryGet<Model>(m_id);
  if (!model) {
    LOG_W("[Entity] fitHitbox: m_id %d has no Model", m_id);
    return;
  }
  const Mesh &mesh = system<ResourceSystem>().getMesh(model->meshHandle);
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  const glm::vec3 size = glm::max(high - low, glm::vec3(0.01f));
  int axis = 0;
  if (size.y >= size.x && size.y >= size.z)
    axis = 1;
  else if (size.z >= size.x && size.z >= size.y)
    axis = 2;
  const int u = (axis + 1) % 3, v = (axis + 2) % 3;
  const float radius = std::max(0.5f * std::max(size[u], size[v]), 0.02f);
  const glm::vec3 mid = 0.5f * (low + high);
  const float inset = std::min(0.5f * radius, 0.45f * size[axis]);

  Hitbox &hitbox = m_engine->has<Hitbox>(m_id) ? m_engine->get<Hitbox>(m_id) : m_engine->addComponent<Hitbox>(m_id);
  hitbox.start = mid;
  hitbox.tip = mid;
  hitbox.start[axis] = low[axis] + inset;
  hitbox.tip[axis] = high[axis] - inset;
  hitbox.radius = radius;
  hitbox.hasPrevious = false;
}

void GameEntity::setHitbox(const HitboxOptions &options) {
  if (!valid())
    return;
  const bool hadModel = m_engine->has<Model>(m_id);
  if (!m_engine->has<Hitbox>(m_id)) {
    m_engine->addComponent<Hitbox>(m_id);
    if (hadModel && (!options.start || !options.tip || !options.radius))
      fitHitbox();
  } else if (hadModel && !options.start && !options.tip && !options.radius) {
    fitHitbox();
  }
  Hitbox &hitbox = m_engine->get<Hitbox>(m_id);
  if (options.start)
    hitbox.start = *options.start;
  if (options.tip)
    hitbox.tip = *options.tip;
  if (options.radius)
    hitbox.radius = std::max(*options.radius, 0.001f);
  hitbox.characters = options.characters;
  hitbox.layers = options.layers;
  hitbox.ignore = options.ignore;
  hitbox.hasPrevious = false;
  hitbox.struck.clear();
  hitbox.active = false;
}

void GameEntity::removeHitbox() {
  if (m_engine)
    m_engine->removeComponent<Hitbox>(m_id);
}

bool GameEntity::hasHitbox() const { return m_engine && m_engine->has<Hitbox>(m_id); }

void GameEntity::resetHitbox() {
  if (!m_engine)
    return;
  if (Hitbox *hitbox = m_engine->tryGet<Hitbox>(m_id)) {
    hitbox->active = false;
    hitbox->hasPrevious = false;
    hitbox->struck.clear();
  }
}

std::vector<SweepHit> GameEntity::sweep(bool active) {
  if (!m_engine)
    return {};
  Hitbox *hitbox = m_engine->tryGet<Hitbox>(m_id);
  const Transform *transform = m_engine->tryGet<Transform>(m_id);
  if (!hitbox || !transform)
    return {};
  if (!active) {
    hitbox->active = false;
    hitbox->hasPrevious = false;
    hitbox->struck.clear();
    return {};
  }

  const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
  const glm::vec3 worldStart = glm::vec3(world * glm::vec4(hitbox->start, 1.0f));
  const glm::vec3 worldTip = glm::vec3(world * glm::vec4(hitbox->tip, 1.0f));
  const float scale =
      std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2]))});
  const float worldRadius = std::max(hitbox->radius * scale, 0.001f);

  const glm::vec3 fromStart = hitbox->hasPrevious ? hitbox->previousWorldStart : worldStart;
  const glm::vec3 fromTip = hitbox->hasPrevious ? hitbox->previousWorldTip : worldTip;
  hitbox->sweptFromStart = fromStart;
  hitbox->sweptFromTip = fromTip;
  hitbox->sweptToStart = worldStart;
  hitbox->sweptToTip = worldTip;
  hitbox->sweptRadius = worldRadius;
  hitbox->previousWorldStart = worldStart;
  hitbox->previousWorldTip = worldTip;
  hitbox->hasPrevious = true;
  hitbox->active = true;

  QueryOptions query;
  query.characters = hitbox->characters;
  if (!hitbox->layers.empty())
    query.layerMask = m_engine->physics().layers().maskOf(hitbox->layers);

  auto &transforms = system<TransformSystem>();
  Entity root = m_id;
  for (int hops = 0; hops < 256; ++hops) {
    const Entity up = transforms.getParent(m_engine->getComponentManager(), root);
    if (up == -1)
      break;
    root = up;
  }
  query.ignore = transforms.getDescendants(m_engine->getComponentManager(), root);
  query.ignore.push_back(root);
  if (hitbox->ignore >= 0 && m_engine->getEntityManager().isAlive(hitbox->ignore)) {
    query.ignore.push_back(hitbox->ignore);
    for (Entity descendant : transforms.getDescendants(m_engine->getComponentManager(), hitbox->ignore))
      query.ignore.push_back(descendant);
  }

  std::vector<RayHit> hits =
      m_engine->physicsSystem().sweepCapsule(fromStart, fromTip, worldStart, worldTip, worldRadius, query);
  hurtboxHits(*m_engine, hits, fromStart, fromTip, worldStart, worldTip, worldRadius, query);
  std::stable_sort(hits.begin(), hits.end(),
                   [](const RayHit &a, const RayHit &b) { return sortKey(a.distance) < sortKey(b.distance); });
  std::vector<SweepHit> fresh;
  for (const RayHit &hit : hits) {
    if (std::find(hitbox->struck.begin(), hitbox->struck.end(), hit.entity) != hitbox->struck.end())
      continue;
    hitbox->struck.push_back(hit.entity);
    fresh.push_back({GameEntity(*m_engine, hit.entity), hit.distance, hit.point, hit.normal, hit.part});
  }
  return fresh;
}
