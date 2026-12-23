// Engine: raycasts, picking and collision queries.

#include "engine/engine.h"
#include "foundation/sortKey.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "rendering/resources/material.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/ui/gameUISystem.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

std::optional<RayHit> Engine::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const std::function<bool(Entity)> &accept, uint32_t layerMask) {
  return m_systemManager.getSystem<CollisionSystem>().raycast(origin, direction, maxDistance, m_componentManager,
                                                              accept, layerMask);
}

std::optional<RayHit> Engine::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const QueryOptions &options) {
  return raycastBoxes(
      origin, direction, maxDistance, [&options](Entity entity) { return options.accepts(entity); }, options.layerMask);
}

bool Engine::canSee(Entity viewer, Entity target, const SightOptions &options) {
  const Transform *from = tryGet<Transform>(viewer);
  const Transform *to = tryGet<Transform>(target);
  if (!from || !to || viewer == target)
    return false;
  const glm::vec3 eye = from->position + glm::vec3(0.0f, options.eyeHeight, 0.0f);
  const glm::vec3 facing = entity(viewer).forward();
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
      query.ignore = {viewer, target};
      query.accept = [this](Entity entity) {
        const RigidBody *body = tryGet<RigidBody>(entity);
        return !body || !body->sensor; // a trigger zone does not block the view
      };
      const std::optional<RayHit> hit =
          distance > 1e-4f ? physics().raycast(eye, toTarget / distance, distance, query) : std::nullopt;
      seen = !hit || hit->distance >= distance - 0.01f;
    }
  }
  navigation().noteSight({viewer, eye, facing, options.range, options.angle, seen});
  return seen;
}

std::optional<Engine::Ray> Engine::screenRay(glm::vec2 windowPosition) {
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? tryGet<Camera>(cameraEntity) : nullptr;
  // The picture the game is drawn in: the editor's Game panel when it is open, else the window
  float width = 0.0f, height = 0.0f;
  const auto &editorUI = m_systemManager.getSystem<EditorUISystem>();
  const glm::vec4 view = editorUI.gameViewRect();
  if (editorUI.gameViewPixels().active && view.z > 0.0f && view.w > 0.0f) {
    width = view.z;
    height = view.w;
  } else {
    int windowWidth = 0, windowHeight = 0;
    SDL_GetWindowSize(m_systemManager.getSystem<WindowSystem>().getWindow(), &windowWidth, &windowHeight);
    width = static_cast<float>(windowWidth);
    height = static_cast<float>(windowHeight);
  }
  if (!camera || width <= 0.0f || height <= 0.0f)
    return std::nullopt;

  // View to normalized device coordinates (y up), then back through the camera onto the near and far planes
  const glm::vec2 ndc(windowPosition.x / width * 2.0f - 1.0f, 1.0f - windowPosition.y / height * 2.0f);
  const glm::mat4 inverse =
      glm::inverse(cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera));
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f);
  glm::vec4 farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  return Ray{glm::vec3(nearPoint), glm::normalize(glm::vec3(farPoint - nearPoint))};
}

std::optional<RayHit> Engine::raycastModels(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                            const std::function<bool(Entity)> &accept) {
  const ModelQueries queries(m_componentManager, m_systemManager.getSystem<ResourceSystem>(),
                             m_systemManager.getSystem<TransformSystem>());
  if (auto hit = queries.raycast(origin, direction, maxDistance, accept)) {
    RayHit result{hit->entity, hit->distance, hit->point, hit->normal};
    result.submesh = hit->submesh;
    return result;
  }
  return std::nullopt;
}

std::optional<float> Engine::terrainHeight(float x, float z) {
  std::optional<float> highest;
  m_componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &ground) {
    if (const Transform *transform = tryGet<Transform>(entity); transform && !has<Hidden>(entity))
      if (const auto height = terrain::heightAt(ground, transform->position, x, z);
          height && (!highest || *height > *highest))
        highest = height;
  });
  return highest;
}

int Engine::terrainLayer(float x, float z) {
  int layer = 0;
  float highest = -std::numeric_limits<float>::max();
  m_componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &ground) {
    const Transform *transform = tryGet<Transform>(entity);
    if (!transform || has<Hidden>(entity))
      return;
    if (const auto height = terrain::heightAt(ground, transform->position, x, z); height && *height > highest) {
      highest = *height;
      layer = terrain::layerAt(ground, transform->position, x, z) + 1;
    }
  });
  return layer;
}

Entity Engine::createTerrain(std::string_view name, const glm::vec3 &position, float size, float height, int samples) {
  const Entity entity = entities().create(std::string(name)).withTransform(position).withComponent<Terrain>().build();
  if (entity == -1)
    return -1;
  Terrain &ground = get<Terrain>(entity);
  ground.size = std::clamp(size, 1.0f, 16384.0f);
  ground.height = std::clamp(height, 0.1f, 4096.0f);
  ground.data = std::make_shared<TerrainData>(samples);
  ground.path = getSceneSerializer().freeTerrainPath(); // written when the scene is saved
  return entity;
}

std::optional<RayHit> Engine::pickModel(glm::vec2 windowPosition) {
  if (auto ray = screenRay(windowPosition))
    return raycastModels(ray->origin, ray->direction);
  return std::nullopt;
}

void Engine::fitCollisionToModel(Entity entity, float fit, bool isStatic) {
  const Model *model = tryGet<Model>(entity);
  const Transform *transform = tryGet<Transform>(entity);
  if (!model || !transform) {
    LOG_W("[Engine] fitCollisionToModel: entity %d needs a Model and a Transform", entity);
    return;
  }
  const Mesh &mesh = m_systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle);
  Transform unmoved = *transform;
  unmoved.position = glm::vec3(0.0f); // the box is relative to the Transform's position
  const glm::mat4 matrix = m_systemManager.getSystem<TransformSystem>().calculateModelMatrix(unmoved);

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

  Collision &collision = has<Collision>(entity) ? get<Collision>(entity) : addComponent<Collision>(entity);
  collision.min = center - half;
  collision.max = center + half;
  collision.isStatic = isStatic;
}

const std::vector<CollisionEvent> &Engine::findCollisions() {
  return m_systemManager.getSystem<CollisionSystem>().findCollisions(m_componentManager);
}

bool Engine::isColliding(Entity a, Entity b) {
  return m_systemManager.getSystem<CollisionSystem>().overlaps(a, b, m_componentManager);
}

void Engine::fitHitboxToModel(Entity entity) {
  const Model *model = tryGet<Model>(entity);
  if (!model) {
    LOG_W("[Engine] fitHitboxToModel: entity %d has no Model", entity);
    return;
  }
  const Mesh &mesh = m_systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle);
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

  Hitbox &hitbox = has<Hitbox>(entity) ? get<Hitbox>(entity) : addComponent<Hitbox>(entity);
  hitbox.start = mid;
  hitbox.tip = mid;
  hitbox.start[axis] = low[axis] + inset;
  hitbox.tip[axis] = high[axis] - inset;
  hitbox.radius = radius;
  hitbox.hasPrevious = false;
}

void Engine::setHitbox(Entity entity, const HitboxOptions &options) {
  if (!isAlive(entity))
    return;
  const bool hadModel = has<Model>(entity);
  if (!has<Hitbox>(entity)) {
    addComponent<Hitbox>(entity);
    if (hadModel && (!options.start || !options.tip || !options.radius))
      fitHitboxToModel(entity);
  } else if (hadModel && !options.start && !options.tip && !options.radius) {
    fitHitboxToModel(entity);
  }
  Hitbox &hitbox = get<Hitbox>(entity);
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

void Engine::removeHitbox(Entity entity) { removeComponent<Hitbox>(entity); }

bool Engine::hasHitbox(Entity entity) { return has<Hitbox>(entity); }

void Engine::resetHitbox(Entity entity) {
  if (Hitbox *hitbox = tryGet<Hitbox>(entity)) {
    hitbox->active = false;
    hitbox->hasPrevious = false;
    hitbox->struck.clear();
  }
}

std::vector<RayHit> Engine::sweepHitbox(Entity entity, bool active) {
  Hitbox *hitbox = tryGet<Hitbox>(entity);
  const Transform *transform = tryGet<Transform>(entity);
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
    query.layerMask = m_layers.maskOf(hitbox->layers);

  auto &transforms = m_systemManager.getSystem<TransformSystem>();
  Entity root = entity;
  for (int hops = 0; hops < 256; ++hops) {
    const Entity up = transforms.getParent(m_componentManager, root);
    if (up == -1)
      break;
    root = up;
  }
  query.ignore = transforms.getDescendants(m_componentManager, root);
  query.ignore.push_back(root);
  if (hitbox->ignore >= 0 && isAlive(hitbox->ignore)) {
    query.ignore.push_back(hitbox->ignore);
    for (Entity descendant : transforms.getDescendants(m_componentManager, hitbox->ignore))
      query.ignore.push_back(descendant);
  }

  std::vector<RayHit> hits = physics().sweepCapsule(fromStart, fromTip, worldStart, worldTip, worldRadius, query);
  hurtboxHits(hits, fromStart, fromTip, worldStart, worldTip, worldRadius, query);
  std::stable_sort(hits.begin(), hits.end(),
                   [](const RayHit &a, const RayHit &b) { return sortKey(a.distance) < sortKey(b.distance); });
  std::vector<RayHit> fresh;
  for (const RayHit &hit : hits) {
    if (std::find(hitbox->struck.begin(), hitbox->struck.end(), hit.entity) != hitbox->struck.end())
      continue;
    hitbox->struck.push_back(hit.entity);
    fresh.push_back(hit);
  }
  return fresh;
}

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
} // namespace

void Engine::hurtboxHits(std::vector<RayHit> &hits, const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                         const glm::vec3 &toStart, const glm::vec3 &toTip, float radius, const QueryOptions &query) {
  auto &ragdolls = m_systemManager.getSystem<RagdollSystem>();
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
  // (only when the hitbox hits characters at all: Hitbox::characters)
  if (query.characters)
    for (Entity entity : physics().overlapSphere(center, reach + radius + 0.6f, query))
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
