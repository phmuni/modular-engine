# Navigation

The walkable map, agents that walk it, and links. Part of the [documentation](README.md).

- [Finding paths](#finding-paths)
- [Enemies and navigation agents](#enemies-and-navigation-agents)
- [Navigation links](#navigation-links)

## Finding paths

`engine.navigation()` finds paths that go around obstacles over a navigation mesh made by [Recast and
Detour](https://github.com/recastnavigation/recastnavigation) (compiled into the engine, never in its headers).
`build` takes the triangles of the static and kinematic bodies from the physics world (dynamic bodies, sensors and
characters are not ground and not obstacles: they move or do not block) and voxelizes them, `cellSize` wide (0.2 by
default, a voxel is a quarter of that high). A surface is walkable when its slope is at most `maxSlope`, an agent (a
capsule of `agentRadius` and `agentHeight`, stepping over ledges up to `stepHeight`) fits above it, and it is at least
`agentRadius` from a wall or an edge. The ground is a surface, not a height field: a bridge and the floor under it, two
floors joined by stairs, a ramp and a ceiling each get their own polygons, and a point's height says which one it is on
(the ground is looked for from `stepHeight` above the point to `agentHeight` below it, so a character's Transform and
its feet both work). A ceiling lower than `agentHeight` leaves what is under it unwalkable. What is above the top of the
bounds (a roof) is not seen.

The map is made of tiles of 64 x 64 voxels (12.8 x 12.8 units by default; a map may hold 2048, so about 580 x 580
units, and the bounds are rounded out to whole tiles). `rebuild(min, max)` makes again only the tiles a box touches
(a door opened, a wall fell) and `markDirty()` everything. An island of ground smaller than `minRegionArea` square
units (8 by default) that nothing leads to is dropped: the top of a tall box or wall has no step up to it. A larger one
(a floor reached by a lift, a closed room) is walkable ground that no path from outside leads to. `findPath` gives the
shortest way as points on the ground, wherever the way turns or the ground changes its slope, and nothing when there
is none (never a part of the way). Cell size is the main cost: a 200 x 200 level with 300 boxes builds in about 140 ms
at 0.2 (and 30 ms at 0.5); heights are quantized to a voxel (0.05 units at the default), a path on a ramp stays within about 0.15 units of it, and
one on stairs of 0.25 steps within about a step of their edges. The map is built when asked: call `build` once the level
exists.

```cpp
NavigationSettings settings;   // cellSize, agentRadius, agentHeight, maxSlope, stepHeight, minRegionArea
engine.navigation().build({-10, -1, -10}, {10, 8, 10}, settings);   // or build(settings), over the static bodies
std::vector<glm::vec3> path = engine.navigation().findPath(from, to);   // on the ground; empty if unreachable
bool ok = engine.navigation().isWalkable(point);
engine.navigation().rebuild({4, -1, -2}, {6, 8, 2});   // after a door opened
```

```lua
nav.build({ agentRadius = 0.35, agentHeight = 1.8 })   -- over the scene's static bodies
local path = nav.path(self.position - vec3(0, 0.9, 0), engine.find("Target").position)
if path then self:move((path[2] - self.position):normalized() * 4) end
nav.rebuild(vec3(4, -1, -2), vec3(6, 8, 2))   -- a door opened: only the tiles it touches are made again
local ground = nav.nearest(self.position, 2)   -- the nearest walkable point within 2 units, or nil
```

Settings has "Show navigation", which draws the walkable polygons and the last path over the scene.
[`examples/assets/scenes/navigation.json`](../examples/assets/scenes/navigation.json) is a small maze where a character with the script
[`nav_walker.lua`](../examples/assets/scripts/nav_walker.lua) walks to a target.

## Enemies and navigation agents

A `NavAgent` makes an entity walk the navigation map on its own: Detour's crowd (`DetourCrowd`, compiled with the rest of
Recast) plans the way to the point it is sent to, steers around walls, corners and the other agents, and each frame
hands the body its velocity. With a `CharacterController` that is the character's `move`, so gravity, steps, slopes and
collisions still apply, and the crowd follows the body: it is put where the body is before every step, so the two never
drift apart (a wall that stops the body slows the agent). Without one the agent moves the Transform itself along the
ground, which is then at its feet; with one the Transform is the capsule's middle as always. Settings (saved in scenes;
where it is going is not): `radius`, `height`, `maxSpeed`, `maxAcceleration`, `stoppingDistance`, `avoidance` (`off`,
`low`, `medium`, `high`: how many samples it takes to go around others), `separation` (how hard agents next to it push
it away), `faceMovement` and `turnSpeed`. A map built again (`nav.build`) or a tile made again under an agent (a door,
streaming) only makes it plan its way anew; its target stays. Up to 256 agents; the crowd's step for 30 agents chasing
one target costs about 0.03 ms a frame on an M-series Mac.

```lua
local guard = engine.create("Guard", { position = vec3(0, 0.9, 0), character = true, agent = { maxSpeed = 3 } })
guard:moveTo(player.position)        -- true, or false with no map / no ground within a unit of the point
if guard:agentState() == "arrived" then ... end   -- "idle", "moving", "arrived" or "unreachable"
guard:setAgentSpeed(1.2)             -- the NavAgent's maxSpeed: a patrol's walk, a chase's run
guard:stopMoving()
if guard:canSee(player, { range = 12, angle = 110 }) then ... end   -- a field of view and a ray that walls block
```

`moveTo` snaps the point to the nearest walkable ground (within a unit). A target nothing leads to (a closed room) sends
the agent to the nearest point it can reach and reports `"unreachable"`. `canSee(target, { range, angle, eyeHeight })`
is true when the target is within `range` of the eye, inside the field of view (`angle` degrees wide, on the ground,
centered on where the entity faces) and a physics ray from the eye to the target's position hits nothing (both
entities' own bodies and sensors are skipped). In the C++ API: `GameEntity::moveTo`, `stopMoving`, `agentState`,
`agentVelocity`, `setAgentSpeed`, `canSee(target, SightOptions)`, `distanceTo`, and `NavAgent` on `EntityDesc::agent`.

[`examples/assets/games/knight/scenes/character.json`](../examples/assets/games/knight/scenes/character.json) has three enemy knights on top of the
[animation example](animation.md#animation-layers), with [`examples/assets/games/knight/scripts/enemy_knight.lua`](../examples/assets/games/knight/scripts/enemy_knight.lua) as the base to copy:
a small state machine in Lua (patrol between waypoints named in a `patrol` property, notice the knight with `canSee` or by
being hit, chase with `moveTo` a few times a second, swing when in reach, give up after `loseTime` out of sight). The
engine walks and sees; the decisions are the script's. The enemies swing with the animation's `damage` window
and hurt through the player's own `takeDamage` field: [`knight.lua`](../examples/assets/games/knight/scripts/knight.lua) keeps the health (a bar
in [`examples/assets/games/knight/ui/hud.rml`](../examples/assets/games/knight/ui/hud.rml)), takes no damage from an enemy in front of the raised shield
(right mouse button) nor during the dodge's `invulnerable` window (Q), flinches with the `hit` layer, goes limp (a [ragdoll](characters.md#ragdoll), pushed away from the enemy) at
zero and gets up at the start with the pose blending back. The enemies turn their heads toward the player while they see him ([look-at](characters.md#look-at)), and every knight's feet stand on the steps and the ramp ([foot IK](characters.md#foot-ik)). Settings > Debug views > "Show agents" draws each agent's next path corners, target,
velocity and state, and the vision cone of what called `canSee` lately (green when it saw its target).

## Navigation links

A `NavLink` joins two places the ground does not: a gap to jump, a ledge to drop from, a ladder. One end is its entity's
position, the other is `to`, in the entity's own space. Paths go over it when that is the shorter way, and an agent that
comes to it walks to its end, is taken across by the engine (through anything in the way, without gravity) and goes on.

```lua
local gap = engine.create("Gap", { position = vec3(-2, 0, 0) })
gap:setNavLink({ type = "jump", to = vec3(4, 0, 0), jumpHeight = 0.5 })                     -- an arc
ledge:setNavLink({ type = "jump", to = vec3(0, -3, -2), bidirectional = false })            -- only down
ladder:setNavLink({ type = "climb", to = vec3(1.2, 3, 0), duration = 2 })                   -- a straight line

-- on the agent's script: play the animation
function onNavLink(self, link, phase)   -- "start" as it leaves the ground, "end" as it is over
  self.model:play(phase == "start" and "Jump" or "Run")
end
```

- **Ends:** each needs walkable ground within `radius` (0.6) of it and about a step up or down. The map stays an agent's
  radius away from edges, so put them a little inside. The far end must be in the same tile of the map as the near one or
  in one beside it: up to 12.8 units always is, at the default cell size. A longer link is warned about and ignored.
- **Types:** `jump` goes over an arc that clears the higher end by `jumpHeight`, in the time a thrown body takes; `climb`
  is a straight line at half the agent's `maxSpeed`; `walk` one at its speed, on its feet: `onGround` stays true and
  `velocity` is the walk's, so the walking animation goes on (over the others it is off the ground). `duration` sets the seconds instead.
- **`manual`:** the engine stops at the link, calls `"start"`, and the agent's script sets its position (neither gravity nor `move`
  moves it) until it calls `self:finishNavLink()`. `entity:teleport` ends the crossing too.
- **Changing it:** a link added, moved, changed, disabled (`enabled`) or removed has its tile of the map made again in the
  background. A link that moves every frame (on an elevator) would do so all the time: switch `enabled` at the stops.
- **`nav.path`** goes over links too, both ends among its points: a script that walks a path itself has to cross them itself.
- **On the way:** `agent:navLink()` is the link being crossed, or nil. `stopMoving` in the air lets it land first. An agent
  with `useLinks = false` never takes any (a troll too big to jump). Several agents may cross at once.
- **Editor:** Add component > Nav Link, with a handle for each end ("Edit in viewport"); "Show navigation" draws every link,
  red when an end has no ground.

C++: `GameEntity::setNavLink(NavLink)`, `removeNavLink`, `navLink`, `finishNavLink`, `Engine::onNavLink`.
[`examples/assets/scenes/nav_links.json`](../examples/assets/scenes/nav_links.json) has a gap, a ladder and a drop.
