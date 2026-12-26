#pragma once
// Pathfinding: a navigation mesh (Recast and Detour, kept inside navigationSystem.cpp) built from the physics world,
// and paths over it that go around obstacles.
//
// build() takes the triangles of the static and kinematic bodies in the bounds (dynamic bodies, sensors and characters
// are not ground and not obstacles: they move or do not block, so a map made from them would be wrong a moment later)
// and voxelizes them, tile by tile. A surface is walkable when its slope is at most `maxSlope`, an agent (a capsule of
// `agentRadius` and `agentHeight`, standing on the ground and stepping over anything up to `stepHeight`) fits above it
// without touching anything, and it is at least `agentRadius` from a wall or an edge. The ground is a surface, not a
// height field: bridges, floors above floors, stairs, ramps and ceilings each get their own polygons, and a path goes
// under a bridge or over it as the ends ask. A ceiling lower than `agentHeight` leaves what is under it unwalkable.
// The bounds cut the world: what lies above their top (a roof) is not seen.
//
// The map is not one piece: a floor reached only by an elevator, or a room closed off, is walkable ground that no path
// from outside leads to. An island smaller than `minRegionArea` square units is dropped, though: the top of a tall box
// or wall is ground that nothing steps up to, and it is what that rule is for (a 2 x 2 post top, a thin wall top).
//
// The map is made of tiles of 64 x 64 voxels (12.8 x 12.8 units at the default cell size), so a big level is many
// small builds, and rebuild() makes again only the tiles a changed part of the level touches. The bounds are rounded
// out to whole tiles on the XZ plane (their height is exact). Heights are quantized to a voxel (a quarter of the cell
// size), and the ground between a polygon's corners follows its detail mesh.
//
// findPath gives the shortest way over the polygons as points on the ground, in world space, with a point wherever the
// way turns or the ground changes its slope (a straight ramp is two points, its feet). A character's Transform sits
// half its height above the ground; points given to the queries may be there or at the feet (see findPath).
//
// Agents: entities with a NavAgent walk the map on their own. Detour's crowd (DetourCrowd) plans each one's way to the
// point it was sent to and steers it around the other agents and the walls beside it; the crowd lives with the map
// and is made again with it (an agent keeps its target across a build()), and a map tile made again under an agent
// (rebuild, streaming) only makes the agent plan its way again. updateAgents runs before the physics step: it puts
// the crowd's agents where their bodies are, steps the crowd, and hands each body the velocity it came to (a
// character's `move`, or the Transform for an entity with no character). The crowd only decides where to go: bodies
// still fall, climb and bump, and the crowd follows them, so an agent never drifts away from its body.
//
// Links: entities with a NavLink join two places the ground does not (see navLink.h). They are part of the tile their
// near end is in; one added, moved, changed or gone has that tile made again. An agent that comes to one leaves the
// crowd while it is taken across, and is put back in it where it lands. A character that is no agent climbs the ladders
// among them at the game's word (climb; navigationClimbing.cpp), map or no map.

#include "components/navAgent.h"
#include "components/navLink.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

class PhysicsSystem;

struct NavigationSettings {
  // The voxel's width on the XZ plane (its height is a quarter of that). Smaller sees thinner walls and narrower gaps
  // and costs more time and memory: about 4 times as much for half the size. Keep it at most about `agentRadius`.
  float cellSize = 0.2f;
  float agentRadius = 0.35f;
  float agentHeight = 1.8f;
  float maxSlope = 45.0f;   // degrees
  float stepHeight = 0.35f; // the highest ledge an agent walks up, rounded up to a voxel's height
  // Islands of ground smaller than this, in square units, are left out (see the file's top); 0 keeps every one
  float minRegionArea = 8.0f;
};

class NavigationSystem : public BaseSystem {
public:
  NavigationSystem(PhysicsSystem &physicsSystem, ComponentManager &componentManager);
  ~NavigationSystem();

  // Builds the map for the box between `min` and `max` from the bodies there are now (the bodies of components just
  // added included). False, with a warning, if the box is empty, not finite, would take more than about 2000 tiles
  // (580 x 580 units at the default cell size) or has no geometry to walk on.
  bool build(const glm::vec3 &min, const glm::vec3 &max, const NavigationSettings &settings = {});
  // The same, over the bounds of every static body in the scene; false when there are none
  bool buildFromScene(const NavigationSettings &settings = {});
  // Builds the whole map again, with the same bounds and settings, at the next update (after moving obstacles)
  void markDirty() { m_dirty = true; }
  // Builds again, now, only the tiles the box between `min` and `max` touches, for a door opened or a wall that fell;
  // the rest of the map stays as it is. False when there is no map or the box is outside its bounds.
  bool rebuild(const glm::vec3 &min, const glm::vec3 &max);
  // Like rebuild, but the tiles are made by update() on another thread, a few at a time, so a big area changing does
  // not stall a frame (a tile takes from half a millisecond to 20, a streamed area is dozens of them). The ground is as
  // it was in the tiles that wait, and the polygons the islands rule drops are judged again when the last is in. False
  // when there is no map or the box is outside it.
  bool queueRebuild(const glm::vec3 &min, const glm::vec3 &max);
  // How many tiles queueRebuild left to make, the ones being made included
  size_t pendingTiles() const { return m_pendingTiles.size() + m_makingTiles; }
  // Builds the map again if marked dirty, and the tiles queueRebuild asked for: on another thread, over the next
  // frames, or all of them now
  void update(bool inBackground = true);

  // Forgets the map, for a scene that replaces the level
  void clear();
  bool isBuilt() const { return m_built; }

  // A path from `from` to `to` as points on the ground, the first at `from` and the last at `to` (each moved to the
  // nearest walkable ground within a unit if it is not on it). The ground a point stands on is looked for from
  // `stepHeight` above it down to `agentHeight` below it: pass the feet or the middle of a character, and of two
  // floors one above the other it takes the one the point is at, not the other. Empty when there is no map, no
  // walkable ground near either end, or no way between them (never a part of the way).
  std::vector<glm::vec3> findPath(const glm::vec3 &from, const glm::vec3 &to);
  // Whether the point is over walkable ground (found as for findPath, without moving it sideways)
  bool isWalkable(const glm::vec3 &point) const;
  // The point itself on the ground if walkable, else the nearest walkable ground within `maxDistance` sideways
  std::optional<glm::vec3> getNearestWalkable(const glm::vec3 &point, float maxDistance = 1.0f) const;

  // The map, for drawing it: calls `visit` with the corners (3 to 6, in order around it) of each
  // polygon with a corner within `radius` of `center` sideways. The pointer is valid during the call.
  void forEachPolygon(const glm::vec3 &center, float radius,
                      const std::function<void(const glm::vec3 *corners, int count)> &visit) const;
  const NavigationSettings &getSettings() const { return m_settings; }
  // The last path findPath found (empty if it found none)
  const std::vector<glm::vec3> &getLastPath() const { return m_lastPath; }
  // How long the last build took
  float getBuildMilliseconds() const { return m_buildMs; }

  // ---- Agents (see NavAgent) ----
  // Before the physics step: see the top of the file. Does nothing to the bodies for a `deltaTime` of 0.
  void updateAgents(float deltaTime);
  // Sends the agent to the nearest walkable ground to `point` (within a unit, found as for findPath: the point may be
  // at the feet or at a character's middle). False, and the agent stays as it was, when the entity has no NavAgent,
  // there is no map or no ground near the point. The way is planned over the next frames; an agent whose target has no
  // way there goes to the nearest point it can reach and reports Unreachable.
  bool moveAgent(Entity entity, const glm::vec3 &point);
  // Forgets where it was going; it stops (its character's `move` becomes 0) and reports Idle
  void stopAgent(Entity entity);
  AgentState agentState(Entity entity) const;
  // The velocity the crowd gave the agent last frame, on the ground (y is 0); 0 for an entity that is no agent
  glm::vec3 agentVelocity(Entity entity) const;
  // Whether the map has the entity's NavLink with both ends on walkable ground
  bool isLinkConnected(Entity link) const;
  // The NavLink the agent is crossing (from its "start" to its "end"), or the character is climbing; -1 for none
  Entity agentLink(Entity entity) const;
  // Ends the crossing where the agent is now: how a script that crosses a `manual` link says it is over (an automatic
  // one is cut short), and how a climber lets go. False when it is not on one.
  bool finishLink(Entity entity);
  // The entity, which is no NavAgent, gets on the Climb link at the nearest place of it, no farther than `reach` from
  // its feet: at either end, or in the middle of a fall. It is carried from then on (see
  // PhysicsSystem::setCharacterCarried), facing the ladder, until it comes off at an end, lets go (finishLink), leaps
  // (its controller's `jump`), falls limp, is moved more than a unit away, or the link is gone or off. False when it
  // cannot: too far, limp, on a link, the ladder is no Climb link or is off, somebody is on that part of it, or it is
  // at the end a one-way link does not begin from. An agent goes over links on its own: false, with a warning.
  bool climb(Entity entity, Entity link, float reach);
  // Up the ladder, down when negative, in units per second, until it is set again; 0 (as it gets on) hangs there
  void setClimbSpeed(Entity entity, float speed);
  // Where a climber, or an agent that crosses a Climb link, is on its ladder; nothing for one that is on none
  std::optional<LadderPlace> climbing(Entity entity) const;
  // Those that began or ended a crossing or a climb since the last call, in order
  struct LinkEvent {
    Entity agent, link;
    bool started;
  };
  std::vector<LinkEvent> takeLinkEvents() { return std::exchange(m_linkEvents, {}); }
  // Lets go of everyone on a link, with no event, for entities put back as they were before (Stop, undo)
  void cancelLinks();
  // Agents in the crowd now, and how long the last updateAgents took
  size_t agentCount() const;
  float getAgentMilliseconds() const { return m_agentMs; }

  // What an agent is doing, for drawing it: where it is (feet), where it is going, how fast, and the next corners of
  // its way (up to 3)
  struct AgentView {
    Entity entity;
    glm::vec3 position, target, velocity;
    AgentState state;
    bool hasTarget;
    std::vector<glm::vec3> corners;
  };
  void forEachAgent(const std::function<void(const AgentView &)> &visit) const;

  // Sight checks made lately (GameEntity::canSee notes each), for drawing the vision cones: from the eye, facing
  // `forward`, `range` far and `angle` degrees wide, and whether the target was seen. Kept for half a second of game
  // time.
  struct SightView {
    Entity entity;
    glm::vec3 eye, forward;
    float range, angle;
    bool seen;
  };
  void noteSight(const SightView &sight);
  void forEachSight(const std::function<void(const SightView &)> &visit) const;

private:
  struct Impl;

  PhysicsSystem &m_physics;
  ComponentManager &m_components;
  std::unique_ptr<Impl> m_impl;

  NavigationSettings m_settings;
  glm::vec3 m_min{0.0f}, m_max{0.0f};
  bool m_built = false;
  bool m_dirty = false;
  float m_buildMs = 0.0f;
  std::vector<glm::vec3> m_lastPath;
  std::vector<std::pair<int, int>> m_pendingTiles;
  size_t m_makingTiles = 0; // on the other thread now
  float m_agentMs = 0.0f;
  float m_agentTime = 0.0f; // game seconds the agents were updated for, to age the sight checks
  std::vector<std::pair<SightView, float>> m_sights; // with the time each was made at
  // The NavLinks as the map's tiles have them, in world space
  struct PlacedLink {
    glm::vec3 from, to;
    float radius;
    bool bidirectional;
    // The ends given to Detour: those, or the ground near them (see settleLinks)
    glm::vec3 mapFrom, mapTo;
  };
  std::unordered_map<Entity, PlacedLink> m_links;
  std::vector<LinkEvent> m_linkEvents;
  // Takes the links there are now, and queues the tiles of those that changed
  void syncLinks();
  // With the tiles in: Detour looks for the ground at a link's end only in the tile the end is in, so one beside a
  // tile's border may miss ground that is well within its radius. Such links get their ends moved onto it, and their
  // tiles are queued. True when any was.
  bool settleLinks();
  void queueTileAt(const glm::vec3 &point);
  void crossLink(Entity entity, float deltaTime);
  bool endCrossing(Entity entity);
  std::vector<Entity> agentsOn(Entity link) const; // those crossing it
  std::optional<LadderPlace> agentClimbing(Entity entity) const;
  // ---- Climbers (navigationClimbing.cpp) ----
  struct Climber {
    Entity link = -1;
    float at = 0.0f;        // along the ladder's way
    float wanted = 0.0f;    // the speed it was given
    float speed = 0.0f;     // the one it had in the last update
    float direction = 0.0f; // past the edge it goes on by itself: 1 to the top, -1 down to the ladder
    glm::vec3 off{0.0f};    // from its place on the way, as it gets on
    glm::vec3 last{0.0f};   // where the feet were put last
  };
  std::unordered_map<Entity, Climber> m_climbers;
  void updateClimbers(float deltaTime);
  bool letGo(Entity entity);
  std::optional<LadderWay> ladderOf(Entity link) const; // nothing when it cannot be climbed now
  // Whether somebody else is on the ladder between there and a body's height past `to`. For an agent (`forAgent`) only
  // climbers count, for agents pass each other; one right where it is counts too, as that one can move away.
  bool climberInTheWay(Entity self, Entity link, const LadderWay &ladder, float from, float to, bool forAgent) const;
  void finishTiles(bool wait);
  std::vector<std::pair<int, int>> tilesTouching(const glm::vec3 &min, const glm::vec3 &max) const;
};
