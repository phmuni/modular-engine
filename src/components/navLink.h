#pragma once
// A way across what the navigation map does not join (Detour's off-mesh connection, Unity's NavMesh Link): a ledge to
// jump down from, a gap, a ladder. One end is the entity's position, the other is `to`; paths and NavAgents go over it
// when it is the shorter way.
//
// Each end needs walkable ground within `radius` of it on the ground and about a step in height (the map keeps an
// agent's radius away from walls and edges, so an end at the very edge still finds it). The far end is in the map's
// tile of the near one or in a tile beside it: a link of up to 12.8 units always is, at the default cell size.
//
// An agent that comes to a link walks to its end and is taken across by the engine: over an arc (Jump), up a ladder
// and over its edge (Climb, see LadderWay) or straight (Walk), through anything in the way and without gravity. Its
// script hears onNavLink(self, link, "start") as it leaves the ground and "end" as it is over, to play the animation.
// With `manual` the script sets the entity's position itself in between (gravity does not pull it either, and a
// character's `move` does nothing) and says when it is done (GameEntity::finishNavLink).
//
// A Climb link is a ladder for the player's character too, one with no NavAgent: GameEntity::climb gets on it, at the
// speed the game gives (setClimbSpeed), and the same events and finishNavLink go with it. It needs no navigation map.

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
  float ledge = 1.0f;              // Climb: the last of the way, on the level over the top's edge (see LadderWay)
  float duration = 0.0f;           // seconds the crossing takes; 0 works it out (see navLinkSeconds)
  bool manual = false;             // the script carries the agent across
  bool enabled = true;             // off: no path goes over it

  bool operator==(const NavLink &o) const {
    return type == o.type && to == o.to && bidirectional == o.bidirectional && radius == o.radius &&
           jumpHeight == o.jumpHeight && ledge == o.ledge && duration == o.duration && manual == o.manual &&
           enabled == o.enabled;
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

// The way of the feet on a ladder: from the lower end up to `edge`, level with the higher one and at most `ledge` from
// it on the ground, and on the level from there. With the ends no farther apart than that it goes straight up; farther,
// the ladder leans. Distances are along it, from the lower end.
struct LadderWay {
  glm::vec3 bottom, edge, top;
  float climb, length; // up to the edge, and the whole
  LadderWay(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to)
      : bottom(from.y <= to.y ? from : to), edge(0.0f), top(from.y <= to.y ? to : from) {
    const glm::vec3 across(top.x - bottom.x, 0.0f, top.z - bottom.z);
    const float apart = glm::length(across);
    edge = top - (apart > 1e-4f ? across * (std::clamp(link.ledge, 0.0f, apart) / apart) : glm::vec3(0.0f));
    climb = glm::distance(bottom, edge);
    length = climb + glm::distance(edge, top);
  }
  glm::vec3 at(float distance) const {
    if (distance <= climb)
      return climb > 0.0f ? glm::mix(bottom, edge, std::max(distance, 0.0f) / climb) : edge;
    return glm::mix(edge, top, std::min((distance - climb) / std::max(length - climb, 1e-6f), 1.0f));
  }
  // How far along it the nearest place to `point` is
  float nearest(const glm::vec3 &point) const {
    const auto along = [&point](const glm::vec3 &a, const glm::vec3 &b) {
      const glm::vec3 way = b - a;
      return std::clamp(glm::dot(point - a, way) / std::max(glm::dot(way, way), 1e-9f), 0.0f, 1.0f);
    };
    const float up = along(bottom, edge) * climb, over = climb + along(edge, top) * (length - climb);
    return glm::distance(at(up), point) <= glm::distance(at(over), point) ? up : over;
  }
};

// Where a character, or an agent, that climbs a ladder is (GameEntity::climbing)
struct LadderPlace {
  float height = 0.0f, length = 0.0f; // along the ladder, and all of it, up to the edge
  float speed = 0.0f;                 // it goes at, down when negative; 0 when somebody is in its way
  bool over = false;                  // getting on or going over the edge at the top, which it does by itself
};

// How long an agent of that top speed takes: the time its jump's arc does, or more if the jump would have it faster
// than twice its speed; half its speed for a climb, its speed for a walk
inline float navLinkSeconds(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to, float maxSpeed) {
  if (link.duration > 0.0f)
    return link.duration;
  const float speed = std::max(maxSpeed, 0.1f);
  float seconds = glm::distance(from, to) / speed;
  if (link.type == NavLinkType::Climb)
    seconds = LadderWay(link, from, to).length * 2.0f / speed;
  if (link.type == NavLinkType::Jump) {
    const NavLinkArc arc(link, from, to);
    seconds =
        std::max(arc.up + arc.down, glm::distance(glm::vec2(from.x, from.z), glm::vec2(to.x, to.z)) / (speed * 2.0f));
  }
  return std::max(seconds, 0.05f);
}

// Where the feet are at `part` (0 to 1) of the crossing
inline glm::vec3 navLinkPoint(const NavLink &link, const glm::vec3 &from, const glm::vec3 &to, float part) {
  if (link.type == NavLinkType::Climb) {
    const LadderWay ladder(link, from, to);
    return ladder.at((from.y <= to.y ? part : 1.0f - part) * ladder.length);
  }
  glm::vec3 point = glm::mix(from, to, part);
  if (link.type == NavLinkType::Jump && part > 0.0f && part < 1.0f) {
    const NavLinkArc arc(link, from, to);
    const float t = part * (arc.up + arc.down);
    point.y = from.y + NavLinkArc::kGravity * t * (arc.up - t * 0.5f);
  }
  return point;
}
