// Ladders climbed at the game's word (NavigationSystem::climb): characters that are no agents, on Climb links.

#include "components/characterController.h"
#include "components/transform.h"
#include "foundation/logger.h"
#include "systems/physics/physicsSystem.h"
#include "systems/scene/navigationMotion.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kGetOnSpeed = 3.0f;  // units per second, from where it stood to the ladder
constexpr float kOverSpeed = 1.5f;   // past the edge, at least
constexpr float kFaceSpeed = 540.0f; // degrees per second
constexpr float kBareHeight = 1.8f;  // the room one with no controller takes
} // namespace

std::optional<LadderWay> NavigationSystem::ladderOf(Entity entity) const {
  const NavLink *link = m_components.tryGet<NavLink>(entity);
  const Transform *transform = m_components.tryGet<Transform>(entity);
  if (!link || !transform || !link->enabled || link->type != NavLinkType::Climb)
    return std::nullopt;
  const glm::vec3 to(TransformSystem::calculateModelMatrix(*transform) * glm::vec4(link->to, 1.0f));
  const LadderWay ladder(*link, transform->position, to);
  return std::isfinite(ladder.length + glm::dot(ladder.bottom, ladder.bottom)) ? std::optional(ladder) : std::nullopt;
}

bool NavigationSystem::climberInTheWay(Entity self, Entity link, const LadderWay &ladder, float from, float to,
                                       bool forAgent) const {
  const auto body = [this](Entity entity) {
    const Transform &transform = m_components.get<Transform>(entity);
    const CharacterController *character = m_components.tryGet<CharacterController>(entity);
    const float height = character ? characterCapsule(*character, transform.scale).height : kBareHeight;
    return std::pair(transform.position - characterAboveFeet(character, transform.scale), height);
  };
  const auto blocks = [&](Entity other) {
    if (other == self || !m_components.has<Transform>(other))
      return false;
    const auto [feet, height] = body(other);
    const float at = ladder.nearest(feet);
    // One going toward it stops a body below or above; one going away never does, so two in one place can part
    if (to >= from && at > from)
      return at - to < body(self).second;
    if (to <= from && at < from)
      return to - at < height;
    return at == from && (to == from || forAgent); // getting on where somebody is
  };
  for (const auto &[entity, climber] : m_climbers)
    if (climber.link == link && blocks(entity))
      return true;
  if (!forAgent)
    for (const Entity agent : agentsOn(link))
      if (blocks(agent))
        return true;
  return false;
}

bool NavigationSystem::climb(Entity entity, Entity link, float reach) {
  if (m_components.has<NavAgent>(entity)) {
    LOG_W("[Navigation] climb: entity %d is a NavAgent, which goes over links on its own (moveTo)", entity);
    return false;
  }
  Transform *transform = m_components.tryGet<Transform>(entity);
  const std::optional<LadderWay> ladder = ladderOf(link);
  if (!transform || !ladder || entity == link || agentLink(entity) != -1)
    return false;
  CharacterController *character = m_components.tryGet<CharacterController>(entity);
  if (character && !m_physics.isCharacterEnabled(entity))
    return false;
  const glm::vec3 feet = transform->position - characterAboveFeet(character, transform->scale);
  Climber climber;
  climber.link = link;
  climber.at = ladder->nearest(feet);
  climber.off = feet - ladder->at(climber.at);
  if (!(glm::length(climber.off) <= reach)) // (nor with a NaN)
    return false;
  const glm::vec3 near = m_components.get<Transform>(link).position;
  const float nearEnd = glm::distance(near, ladder->bottom) <= glm::distance(near, ladder->top) ? 0.0f : ladder->length;
  if (!m_components.get<NavLink>(link).bidirectional && std::abs(climber.at - nearEnd) > ladder->length * 0.5f)
    return false;
  if (climberInTheWay(entity, link, *ladder, climber.at, climber.at, false))
    return false;
  if (climber.at > ladder->climb)
    climber.direction = -1.0f;
  climber.last = feet;
  m_climbers[entity] = climber;
  if (character)
    character->jump = 0.0f; // one asked for before is no leap off it
  m_physics.setCharacterCarried(entity, true);
  m_linkEvents.push_back({entity, link, true});
  return true;
}

void NavigationSystem::setClimbSpeed(Entity entity, float speed) {
  const auto climber = m_climbers.find(entity);
  if (climber != m_climbers.end() && std::isfinite(speed))
    climber->second.wanted = speed;
}

std::optional<LadderPlace> NavigationSystem::climbing(Entity entity) const {
  const auto it = m_climbers.find(entity);
  if (it == m_climbers.end())
    return agentClimbing(entity);
  const Climber &climber = it->second;
  const std::optional<LadderWay> ladder = ladderOf(climber.link);
  const float length = ladder ? ladder->climb : 0.0f;
  return LadderPlace{std::min(climber.at, length), length, climber.speed,
                     climber.at > length || glm::length(climber.off) > 0.0f};
}

bool NavigationSystem::letGo(Entity entity) {
  const auto climber = m_climbers.find(entity);
  if (climber == m_climbers.end())
    return false;
  m_physics.setCharacterCarried(entity, false);
  m_linkEvents.push_back({entity, climber->second.link, false});
  m_climbers.erase(climber);
  return true;
}

void NavigationSystem::updateClimbers(float deltaTime) {
  std::vector<Entity> climbers; // letGo takes them out of the map
  for (const auto &[entity, climber] : m_climbers)
    climbers.push_back(entity);
  std::sort(climbers.begin(), climbers.end()); // the same one goes first in every run
  for (const Entity entity : climbers) {
    Climber &climber = m_climbers.at(entity);
    const std::optional<LadderWay> ladder = ladderOf(climber.link);
    Transform *transform = m_components.tryGet<Transform>(entity);
    CharacterController *character = m_components.tryGet<CharacterController>(entity);
    if (!ladder || !transform || m_components.has<NavAgent>(entity) ||
        (character && !m_physics.isCharacterEnabled(entity))) {
      letGo(entity);
      continue;
    }
    const glm::vec3 up = characterAboveFeet(character, transform->scale);
    if (glm::distance(transform->position - up, climber.last) > kAgentTeleport) { // put somewhere else by the game
      letGo(entity);
      continue;
    }
    if (character && std::isfinite(character->jump) && character->jump > 0.0f) {
      letGo(entity);
      m_physics.launchCharacter(entity, character->jump);
      character->jump = 0.0f;
      continue;
    }

    // Getting on, then along the ladder; past its edge by itself, the way it was going or is told to
    climber.speed = 0.0f;
    bool done = false;
    const float before = climber.at = std::min(climber.at, ladder->length); // (the link may have changed)
    if (const float off = glm::length(climber.off); off > 0.0f) {
      climber.off *= std::max(1.0f - kGetOnSpeed * deltaTime / off, 0.0f);
    } else {
      float speed = climber.wanted;
      if (before > ladder->climb) {
        if (speed != 0.0f)
          climber.direction = speed > 0.0f ? 1.0f : -1.0f;
        speed = climber.direction * std::max(std::abs(speed), kOverSpeed);
      }
      float after = before + speed * deltaTime;
      if (before > ladder->climb && after < ladder->climb)
        after = ladder->climb; // on the ladder: it hangs there until told
      if (after != before && climberInTheWay(entity, climber.link, *ladder, before, after, false))
        after = before;
      if (after > ladder->climb && before <= ladder->climb)
        climber.direction = 1.0f;
      done = speed > 0.0f ? after >= ladder->length : speed < 0.0f && after <= 0.0f;
      climber.at = std::clamp(after, 0.0f, ladder->length);
      climber.speed = (climber.at - before) / deltaTime;
    }
    climber.last = ladder->at(climber.at) + climber.off;
    transform->position = climber.last + up;
    turnToward(*transform, ladder->top - ladder->bottom, kFaceSpeed * deltaTime);
    if (done)
      letGo(entity);
  }
}
