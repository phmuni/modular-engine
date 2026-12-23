#pragma once
// A way across what the navigation map does not join (Detour's off-mesh connection, Unity's NavMesh Link): a ledge to
// jump down from, a gap, a ladder. One end is the entity's position, the other is `to`; paths and NavAgents go over it
// when it is the shorter way.
//
// Each end needs walkable ground within `radius` of it on the ground and about a step in height (the map keeps an
// agent's radius away from walls and edges, so an end at the very edge still finds it). The far end is in the map's
// tile of the near one or in a tile beside it: a link of up to 12.8 units always is, at the default cell size.
//
// An agent that comes to a link walks to its end and is taken across by the engine: over an arc (Jump) or straight
// (Climb, Walk), through anything in the way and without gravity. Its script hears
// onNavLink(self, link, "start") as it leaves the ground and "end" as it is over, to play the animation. With `manual`
// the script sets the entity's position itself in between (gravity does not pull it either, and a character's `move`
// does nothing) and says when it is done (GameEntity::finishNavLink).

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

enum class NavLinkType { Jump, Climb, Walk };

struct NavLink {
  NavLinkType type = NavLinkType::Jump;
  glm::vec3 to{0.0f, 0.0f, -3.0f}; // the far end, in the entity's own space (it turns and scales with the entity)
  bool bidirectional = true;       // off: only from the entity to `to` (a ledge too high to climb back)
  float radius = 0.6f;             // how far from each end the walkable ground may be
  float jumpHeight = 0.5f;         // Jump: how far above the higher end the arc goes
  float duration = 0.0f;           // seconds the crossing takes; 0 works it out (see navLinkSeconds)
  bool manual = false;             // the script carries the agent across
  bool enabled = true;             // off: no path goes over it

  bool operator==(const NavLink &o) const {
    return type == o.type && to == o.to && bidirectional == o.bidirectional && radius == o.radius &&
           jumpHeight == o.jumpHeight && duration == o.duration && manual == o.manual && enabled == o.enabled;
  }
};

// The arc of a jump: seconds going up to its top and down from there, as a thrown body would
struct NavLinkArc {
  static constexpr float kGravity = 9.81f;
  float up, down;
  NavLinkArc(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to) {
    const float rise = std::max(link.jumpHeight, 0.05f) + std::max(to.y - from.y, 0.0f);
    up = std::sqrt(2.0f * rise / kGravity);
    down = std::sqrt(2.0f * (rise - (to.y - from.y)) / kGravity);
  }
};

// How long an agent of that top speed takes: the time its jump's arc does, or more if the jump would have it faster
// than twice its speed; half its speed for a climb, its speed for a walk
inline float navLinkSeconds(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to, float maxSpeed) {
  if (link.duration > 0.0f)
    return link.duration;
  const float speed = std::max(maxSpeed, 0.1f);
  float seconds = glm::distance(from, to) / speed;
  if (link.type == NavLinkType::Climb)
    seconds *= 2.0f;
  if (link.type == NavLinkType::Jump) {
    const NavLinkArc arc(link, from, to);
    seconds =
        std::max(arc.up + arc.down, glm::distance(glm::vec2(from.x, from.z), glm::vec2(to.x, to.z)) / (speed * 2.0f));
  }
  return std::max(seconds, 0.05f);
}

// Where the feet are at `part` (0 to 1) of the crossing
inline glm::vec3 navLinkPoint(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to, float part) {
  glm::vec3 point = glm::mix(from, to, part);
  if (link.type == NavLinkType::Jump && part > 0.0f && part < 1.0f) {
    const NavLinkArc arc(link, from, to);
    const float t = part * (arc.up + arc.down);
    point.y = from.y + NavLinkArc::kGravity * t * (arc.up - t * 0.5f);
  }
  return point;
}
