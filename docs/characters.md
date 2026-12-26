# Characters and combat

Foot IK, look-at, spring bones, ragdolls, weapons. Part of the [documentation](README.md).

- [Foot IK](#foot-ik)
- [Look-at](#look-at)
- [Spring bones](#spring-bones)
- [Bone sockets, weapon hitboxes and hidden parts](#bone-sockets-weapon-hitboxes-and-hidden-parts)
- [Ragdoll](#ragdoll)
- [Hurtboxes](#hurtboxes)
- [The duel: combat out of modules](#the-duel-combat-out-of-modules)

## Foot IK

Feet that stand on stairs, ramps and uneven ground instead of sliding through them or hanging over them, and a pelvis that
drops so the lower foot reaches. It is opt-in per state machine, in the file, and costs nothing for a machine without it:

```json
{ "footIK": true,
  "states": [
    { "name": "locomotion", "blend": { "param": "speed", "clips": [ ... ] } },
    { "name": "air", "clip": "Jump_Idle", "footIK": false } ] }
```

`"footIK": true` finds the legs by the bones' names (`upperleg.l`, `thigh_r`, `mixamorig:LeftUpLeg`, ... in
[`rendering/resources/skeletonRoles.h`](../src/rendering/resources/skeletonRoles.h)); a rig named otherwise says which bones are the legs:
`"footIK": { "legs": [{ "hip": "thigh_L", "knee": "shin_L", "foot": "foot_L" }, ...], "pelvis": "hips", "maxStep": 0.4 }`
(`maxStep`, 0.4 world units, is how far above and below the character's feet it looks for ground). A state says
`"footIK": false` to turn it off in that state (a base layer state only).

- **What it does, each frame**, on the pose after the clips and layers and before the joint matrices: a physics ray goes
  down from each foot (and one from the model's origin) to find the ground, skipping the character itself, sensors and
  ragdolls; the animation stands on the highest of the three (the one the capsule rests on), and each foot is moved by how
  far its own ground is from that, with an analytic two-bone solver (hip, knee, foot) that keeps the way the knee bends,
  and the pelvis lowered by the lowest foot's need so it can reach; the sole leans to the ground's slope, up to 30 degrees. All of it
  is smoothed over time, so a step does not pop.
- **Planted feet only**: a foot the clip lifts off the ground (a swing, a step) is left to the clip; the weight goes from 1
  at the ankle's own height to 0 about 0.18 units above it. On flat ground nothing changes (the pose equals the animation's).
- **Fades out** (about a tenth of a second) in the air (the `CharacterController`'s `onGround` is false), in a state with
  `"footIK": false`, and while a state with [root motion](animation.md#root-motion) moves the character (a dodge roll's feet are not on the
  ground to plant). A model with no `CharacterController` counts as on the ground.
- Assumes the model's origin is where its feet stand (the knight's is) and that it faces +Z in its own space (glTF's front).
- **Cost** (M-series Mac, Release): about 2 microseconds per character per frame on flat ground (three rays and a few
  matrix passes), the "foot ik" row of the profiler; 400 knights: 0.9 ms. Machines without the graph's `footIK` pay a branch.

In the example, [`animators/knight.json`](../examples/assets/games/knight/animators/knight.json) has `"footIK": true` and turns it off in the `air`,
`landing` and `dead` states: walk the knight onto the steps of [`character.json`](../examples/assets/games/knight/scenes/character.json) and its feet
land on each one.

## Look-at

`entity:lookAt(target, options)` turns bones of the entity's skeleton toward a point, or toward another entity (followed as it
moves), after the animation: a guard's head following the player, a turret's operator watching. `entity` is the animated
model, or an entity above it (the knight's capsule: the first skinned model below it is used). `lookAt(nil)` lets go.

```lua
enemy.model:lookAt(player, { maxAngle = 60, weight = 0.9 })     -- chest and head toward him
enemy.model:lookAt(vec3(4, 1.6, 0), { bones = { "head" }, offset = vec3(0, 0.2, 0) })
enemy.model:lookAt(nil)                                          -- let go: it eases out
if enemy.model:isLookingAt() then ... end
```

C++: `GameEntity::lookAt(point | entity, LookAtOptions)`, `stopLookAt()`, `isLookingAt()`.

- **Options**: `weight` (0 to 1, how much of the turn it takes), `maxAngle` (degrees the bones may turn in all, away from where
  the animation has them; 70), `speed` (how fast it follows, 1/s; 8: it eases in and out, so a target that jumps
  does not snap the head), `bones` (names, root first; the turn is shared equally among them; default the humanoid's chest and head)
  and `offset` (added to the target: aim at an entity's head, not its middle).
- The last bone's front is the model's +Z at rest (glTF), whatever the bone's own axes are; the bones turn about themselves so the front
  points at the target, as far as `maxAngle` lets them. A skeleton without the bones ignores the call (logged once).
- A machine's layers, foot IK and the rest of the pose are not touched: it works on the final pose, so it also turns the head over an
  attack. About 2.5 microseconds per entity per frame while it is on. The enemy knight
  ([`enemy_knight.lua`](../examples/assets/games/knight/scripts/enemy_knight.lua)) calls it while it hunts the player and lets go when it stops.

## Spring bones

Secondary motion for capes, hair, ropes, tails and banners: a `SpringBones` component on an animated model simulates every
skeleton node below each chain's `root` bone in world space after the animation (and after look-at and ragdoll overrides), so
moving or turning the character makes the chain lag, hang with gravity, spring back toward the animated pose, and stay out of
simple sphere and capsule colliders attached to bones of the same skeleton.

In a scene or prefab (`"SpringBones"`):

```json
"SpringBones": {
  "chains": [
    { "root": "cape_1", "stiffness": 1.5, "drag": 0.3, "gravity": [0, -1, 0], "radius": 0.03 }
  ],
  "colliders": [
    { "bone": "chest", "offset": [0, 0.1, 0], "tail": [0, 0.5, 0], "radius": 0.18 }
  ],
  "weight": 1.0
}
```

From Lua (or `springBones = { ... }` in `engine.create`):

```lua
banner:setSpringBones({
  chains = { { root = "banner_root", stiffness = 1.2, drag = 0.35, gravity = vec3(0, -1, 0), radius = 0.03 } },
  colliders = { { bone = "chest", offset = vec3(0, 0.1, 0), tail = vec3(0, 0.5, 0), radius = 0.18 } },
  weight = 1.0
})
banner:resetSpringBones()   -- snap back to the animated pose on the next update (no swing)
banner:removeSpringBones()
```

C++: `SpringBones`, `SpringChain`, `SpringCollider` (`src/components/springBones.h`), `GameEntity::setSpringBones` /
`removeSpringBones` / `resetSpringBones`, `GameEntity::setSpringBones` / `removeSpringBones` / `resetSpringBones`, and
`EntityDesc::springBones`. Setting `SpringBones` adds an `Animator` automatically if the entity does not have one yet.

- **Fixed steps & reset**: simulated in fixed `1/60 s` substeps (up to 4 per pose, keeping leftover time so behavior does not
  depend on FPS). Chains snap back to the animated pose with zero velocity when the state is new, the component or model
  changes, `deltaTime > 0.25 s`, the entity jumps more than 2 m between poses (a teleport), or `resetSpringBones()` is called.
  While paused (`deltaTime == 0`), the last simulated rotations are held so the pose does not jump.
- **Colliders & ragdoll**: a collider with `tail == offset` is a sphere; otherwise a capsule from `offset` to `tail` in that
  bone's space (entity scale applies to the radius; bone scale does not). Bones owned by an active ragdoll override
  (`weight >= 0.999`) are left to the ragdoll. Missing bone names log one warning per entity and name and are ignored.
- **Editor**: add or edit chains and colliders in the **Spring Bones** inspector section, and enable **Settings > Debug views >
  Show spring bones** to draw simulated chains and colliders. Demo scene: [`spring_bones.json`](../examples/assets/scenes/spring_bones.json).
- **Not included**: collision with the physics world (walls, floor) or other characters, wind, vertex cloth simulation, gizmo
  editing of chains, or simulation while the editor is frozen.

## Bone sockets, weapon hitboxes and hidden parts

**Sockets.** An entity can follow a bone of an animated model instead of the model's origin: a sword in a hand, a helmet on a
head, a lantern on a belt. It is placed after the animation poses the skeleton each frame (so it never lags a frame behind the
mesh), and its own children follow it. The position, rotation and scale you give are relative to the bone, in the bone's axes
(the model's own scale and rotation are inherited, as with any parent).

```lua
sword:attachTo(knight, "handslot.r", { offset = vec3(0, 0.05, 0), rotation = vec3(0, 90, 0) }) -- snaps to the hand
sword:attachTo(knight, "handslot.r", { keepWorld = true })   -- stays where it is, follows the bone from there
sword:attachTo(nil)                                          -- (or sword:detach()) lets go, keeping its place in the world
sword:attachedBone()                                         -- "handslot.r", or "" when it is not on a bone
knight:bones()                                               -- every bone name of the skeleton (the editor lists them too)
engine.create("Lantern", { model = "models/lantern.glb", socket = { target = knight, bone = "hips", offset = vec3(0.2, 0, 0) } })
```

`target` is the animated model, or an entity above it (the knight's capsule: the first skinned model below it is used, and that
model becomes the parent). A bone the skeleton does not have fails with a warning and attaches nothing (`false`); if the model
later changes to one without the bone (or loses its skeleton), the entity stays at the model's origin and warns once. Attaching
again, or `setParent`, replaces the link. The socket is a child like any other: it is destroyed with the model, saved in scenes
(`"bone"` in its `Parent`), prefabs and kept through Play and Stop. C++: `GameEntity::attachTo(target, bone, AttachOptions)`,
`detach()`, `attachedBone()`, `bones()`, `GameEntity::attachTo`, `EntityBuilder::withSocket(parent, bone)`, `EntityDesc::socket`.
In the editor, the Properties panel of a child of an animated model has a **Bone** combo ("(none)" is a plain child) and,
with a bone picked, **Bone offset / rotation / scale** in the bone's space; moving it with the gizmo works too.

**Hitboxes.** A `Hitbox` is a capsule along a weapon (`start` to `tip` in the entity's own space, scaled by its Transform,
`radius` thick). While a swing's damage window is open, `entity:sweep(true)` sweeps it from where the blade was at the last
call to where it is now, across the translation *and* the rotation of the swing, so a fast swing cannot pass through anyone
between two frames, and returns the targets struck for the first time in this swing; `sweep(false)` (or `resetHitbox()`) ends
the swing, so the next window can hit them again. The first call of a swing only checks the pose it starts in.

```lua
sword:setHitbox({ start = vec3(0, 0.4, 0), tip = vec3(0, 1.4, 0), radius = 0.3, layers = { "enemy" }, characters = true, ignore = other })
-- each frame:
for _, hit in ipairs(sword:sweep(model:inAnimationWindow("damage"))) do
  hit.entity:takeHit(self)      -- hit.point, hit.normal, hit.distance (along the sweep) too
end
```

Without `start`, `tip` or `radius` the capsule is fitted along the longest axis of the entity's `Model` (`fitHitbox()` does it
again). The weapon's own hierarchy up to the root (the wielder, its capsule, its shield) is never struck, `ignore` skips one more
entity and its children, `layers` limits it to collision layers and `characters = false` leaves out `CharacterController`s. A
ragdoll's pieces report the entity they belong to. To hit a character bone by bone, give it [hurtboxes](#hurtboxes). Limits: a swing that turns 180 degrees or more between two frames has no
shortest arc to sweep along; the blade's base moves in a straight line over a frame, so a frame's wide turn about a point far
from the blade bends the covered volume slightly. `physics.sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options)` is
the same query on its own. C++: `GameEntity::setHitbox(HitboxOptions)`, `sweep(active)`, `resetHitbox()`, `fitHitbox()`,
`GameEntity::sweep`. The component is saved in scenes. In the editor the Properties panel has a **Hitbox** section (start,
tip, radius, Fit to model, characters, layers), and Settings > Debug views > **Show hitboxes** draws every capsule (the
selected one brighter) and, while a swing is sweeping, the volume it covered since the last frame in red.

In the knight example the blade is a `Hitbox` on the "Knight Sword" entity (and "Enemy N Sword"), a child of the model that
follows the bone `handslot.r`: the sword you see is still the one in the model's file (its parts are rigid nodes of the same
glb), and the hitbox lies along it, radius 0.3 so a swing hits what its path comes near, as the old overlap sphere did
(`scripts/knight.lua`, `scripts/enemy_knight.lua`: `sword:sweep(model:inAnimationWindow("damage"))`).

**Hidden parts.** `entity:setVisible(false, part)` hides one part of a model (and its shadow): `part` is a submesh number (from
0, as the editor lists them) or a name, like `setColor`. `entity:isVisible(part)` asks. It is how you swap a sword baked into a
character's file for a separate weapon entity on a socket: hide the built-in part and attach the other. Hidden parts are saved
in scenes (`"visible": false` in the model's `parts`) and have a **Visible** checkbox in the Material section of the Properties
panel. A model with hidden parts is not an occluder for the occlusion culling.

## Ragdoll

A character that goes limp and falls by physics: `entity:ragdoll(true, { impulse = vec3, at = vec3 })` on the character (the entity
with the `CharacterController`), on its model, or on a parent of either. C++: `GameEntity::ragdoll(on, RagdollOptions)`,
`isRagdoll()`. The limp state is not saved in scenes (the game puts a character in it); the settings below are.

```lua
-- the killing blow: push it away from the attacker, at the chest (the default point)
knight.model:ragdoll(true, { impulse = (knight.position - attacker.position):normalized() * 90 })
...
knight.model:ragdoll(false, { blendBack = 0.6 })   -- get up: the pose blends back to the animation over 0.6 s
if knight.model:isRagdoll() then ... end           -- true while the bodies are there (not while blending back)
```

- **On**: a jointed capsule per bone is made at the pose the character has now, moving with the character's velocity (a character
  that falls dead while running keeps running as it goes). The `CharacterController` steps out of the physics world
  (`onGround` is false, `move` is ignored) and the animation stops posing the bones that have a body: the skeleton follows the
  bodies every frame (the nodes with no body, like hands and toes, follow their parent). The character's `Transform` follows the hips, so the model,
  its bounds and the camera that follows it are where the body is. `impulse` (kg * units/s) is shared: half at `at` (a world point, the
  chest by default) on the nearest bone, half over all of them by mass. A second `ragdoll(true, ...)` on a limp character is a second blow.
- **Off**: the bodies go, the character is put on the ground below where the hips ended, turned to face the way the body lies
  (the hips' front if it lies level, else head-first for face down and feet-first for face up), and its controller is back;
  the pose blends from the ragdoll's, as it was, to the animation's over `blendBack` seconds (0: at once). Move the character (a respawn
  point) right after `ragdoll(false)`: the blend goes along with it.
- **Description**: made from the skeleton: the bones are found by name (the same as [foot IK](#foot-ik)): hips, spine, chest,
  head, upper and lower arms and legs and feet (hands are left to the forearm). Each capsule runs from its bone to the next
  one's joint; the radius is a share of the model's height by the bone's role, the mass a share of 70 kg; the joints are swing-twist
  (shoulders, hips, spine, head, ankles) or hinge (elbows and knees, which bend the way they do on a person: forearms forward,
  shins back, about 145 degrees) with the limits a person has, measured from the pose the ragdoll starts in.
- **Any other skeleton** (an animal, a tentacle; one whose names do not say hips, head, two legs and two arms) goes limp too, made from
  the mesh each joint moves: the capsules of its [hurtboxes](#hurtboxes) a little thinner, the 70 kg shared by their volume, and every joint a
  ball that swings 40 degrees and twists 25, since nothing says which one is a knee. A knee can therefore bend the wrong way until its
  bone's **Joint** is set to **Hinge** (`"joint": "hinge"` in the file): it then folds the way the limb is bent at rest, up to 145 degrees, and
  straightens but no further (`flex` changes both, in degrees from the rest pose). It gets up with its root bone where it lay.
- **`assets/ragdolls/<model file name>.json`** changes it: `{ "mass": 70, "feet": true, "bones": { "upperarm.l": { "radius": 0.07,
  "mass": 3, "swing": 80, "twist": [-40, 40] }, "lowerleg.l": { "flex": [0, 140] }, "head": { "skip": true } } }`
  (names are the skeleton's nodes; radius in model units; `skip` leaves a bone to the one above). A bone also takes `length`
  (its capsule's length), `swingNormal` and `swingPlane` (the swing cone's two half-angles, degrees; `swing` sets both).
  The editor's **Ragdoll** section (Properties, for an entity with an animated model; closed at first when it is not a humanoid) writes this file: Save writes what
  the file had (skipped bones included) with the values changed in the panel on top, Revert reads it again. Go limp and Get up work in Play.
- **Ragdoll settings** (`RagdollSettings`; `entity:setRagdollSettings{ asset, massScale, startLimp, blendBack }`, `entity:removeRagdollSettings()`, `engine.create{ ragdoll = {...} }`; in the editor the Ragdoll section's "This character" fields, stored on the first change, Reset drops them): one character's settings, saved in scenes and prefabs. `asset` names another ragdoll file under `assets/` for this character only, so two characters sharing a model can differ; `massScale` multiplies every body's mass; `startLimp` makes it go limp as the game runs (a corpse placed in the level, not while editing); `blendBack` is the get-up blend when `ragdoll(false)` gets no `blendBack`. It sits on the character or on its model (the one nearer the model wins). Without it a character still goes limp from script, with the model's file and the defaults.
- **Editor**: the Ragdoll section's bones are the file the character uses, shared by every entity naming it (the label says which). Asset edits are undone with Ctrl+Z, interleaved with the scene's undo in the order they happened; Undo does not touch the file, Save does. The component's fields are scene edits.
- **Physics**: the bodies are dynamic, on their own `ragdoll` collision layer (so `setLayersCollide("ragdoll", "enemy", false)`
  keeps corpses out of the way), collide with the world and not with each other nor with their character, and give no
  contact events (`onContact`) to the entity. A ray or an overlap query that hits one reports the character's entity, so a sword
  still finds a body on the ground. Navigation ignores them. Destroying the character takes its bodies with it, and so does stopping the game.
- **Stability**: capsules with friction, joint friction and damping, and more solver iterations than a prop gets; the knight comes to rest in
  about four seconds. A joint's limits are soft under a hard blow (the worst seen is a few degrees past).

The example: the player knight and the enemy knights of [`character.json`](../examples/assets/games/knight/scenes/character.json) and its training
dummy go limp with a push away from the blow ([`knight.lua`](../examples/assets/games/knight/scripts/knight.lua),
[`enemy_knight.lua`](../examples/assets/games/knight/scripts/enemy_knight.lua), [`knight_dummy.lua`](../examples/assets/games/knight/scripts/knight_dummy.lua)), instead of the
`Death_A` clip, and get up with the pose blending back (the player at the start; `K` toggles it).

## Hurtboxes

Weapons hit a character on its `CharacterController`'s capsule. With a `Hurtboxes` component they hit its body instead: a capsule on each
bone of its animated model, posed by the animation (or by its ragdoll while it is limp), and the hit says which bone it was.

```lua
enemy:setHurtboxes()                                   -- as fitted to the mesh
for _, hit in ipairs(sword:sweep(true)) do
  hit.entity:takeHit(self, hit.bone == "head" and 2 or 1) -- a function of the enemy's script
end
enemy:setHurtboxEnabled("lowerarm.l", false)           -- behind the shield: the blade passes through
```

- **Fit**: each capsule is fitted to the mesh around its bone when the model loads (the skin that bone moves most, and rigid pieces hung
  right on it such as a helmet; not a sword or shield hung from a hand slot), thick enough to hold 95 % of those vertices and as long as they
  reach. They are not the [ragdoll](#ragdoll)'s capsules, which stay thin so a limp body does not catch on itself.
- **Which bones**: a humanoid has the ones of its ragdoll (hands go with the forearm). Any other skeleton, an animal's or a tentacle's, has
  one per joint that moves enough of the mesh; small ones (fingers, ears) go with the joint above. `entity:hurtboxBones()` lists them.
- **Per bone**: on or off (`setHurtboxEnabled`, `isHurtboxEnabled`), or a capsule set by hand in the bone's own space and the model's
  units: `setHurtboxes{ scale = 1.1, bones = { head = false, ["upperarm.l"] = { start = vec3(0, 0, 0), tip = vec3(0, 0.3, 0), radius = 0.1 } } }`.
  `scale` thickens all of them. With every bone off, weapons do not hit the character at all; `removeHurtboxes()` gives it its capsule back.
- **Editor**: Add Component > **Hurtboxes**, on the character or its model (the one nearer the model wins); without a
  `CharacterController`, on the entity that has the body. The section has the thickness, a
  tick per bone and the picked bone's Start, Tip and Radius; **Edit in viewport** puts handles on its ends, middle and
  radius and picks a bone by a click on its capsule ([how](editor.md#editing-a-light-an-emitter-or-a-hitbox-in-the-view)), and **Back to the fit** drops what
  was set by hand (`*` in the list). A bone with a pair on the other side, by its name (`upperarm.l`, `LeftArm`, `L Thigh`, `ThighL`), has **Copy to**
  that one, which gives it the capsule in a mirror and the same on or off, and a button for all the bones of its side (a fitted one
  makes its pair fitted). The mirror is the model's rest pose, so it is exact when that is the same on both sides. Settings > Debug views > **Show hitboxes** draws them all, in yellow, the ones that are off in gray.
- **Only sweeps see them** (`Hitbox`, `entity:sweep`): rays, overlap queries and physics contacts still find the capsule or the body, and no
  physics bodies are made. The hitbox must hit characters (`characters`, on by default) for a limb outside the capsule to count.
- **C++**: `GameEntity::setHurtboxes(Hurtboxes)`, `removeHurtboxes()`, `setHurtboxEnabled(bone, on)`, `isHurtboxEnabled(bone)`,
  `hurtboxBones()`, `EntityDesc::hurtboxes`; `engine.create{ hurtboxes = true }` in Lua.
- **Older projects**: it was a switch of the ragdoll settings. Scenes and prefabs with `"Ragdoll": { "hurtboxes": true }` get the component as
  they load (and keep it when saved), and `setRagdollSettings{ hurtboxes = true }` in Lua still adds it. In C++, `RagdollSettings::hurtboxes` is gone: call
  `setHurtboxes()`. A ragdoll file's `hurtScale` and `hurtRadius` (for all, or in a bone) still change a humanoid's fit.

## The duel: combat out of modules

[`examples/assets/games/duel`](../examples/assets/games/duel) is a small game of its own: the knight against a guard, with
stamina, poise and moves that commit. `./bin/engine scene ../examples/assets/games/duel/scenes/arena.json` is the practice
arena (`arena_group.json` has three guards, one of each kind, `arena_boss.json` the boss), `scenes/map.json` the level with its
three streamed areas, whose guards differ only by their script's properties, and the boss in the cathedral's chapel. WASD walks, Shift runs, the left mouse button attacks (behind a guard, or before one whose shield gave way, it is a stab that does far more; F, or Shift with it, the heavy one), the right one
blocks, Space dodges, Tab or the middle button locks on, E lights a bonfire, rests at it, walks through a boss's fog and climbs a ladder (W and S on it, Space lets go); a gamepad works too ([`input.json`](../examples/assets/games/duel/input.json)).

The rules are Lua modules in [`scripts/combat/`](../examples/assets/games/duel/scripts/combat), each of which knows as little as it can:

| Module | What it is |
|---|---|
| `stamina.lua`, `poise.lua`, `input_buffer.lua` | A value with its rules; no engine calls, no knowledge of who has it |
| `fighter.lua` | What a blow does to health, stamina, poise and shield. The parts are given to it, and all but the health are optional |
| `turns.lua` | Who may attack someone now: a group comes in one at a time, in the order it asked |
| `patterns.lua` | What a boss does next: chains of moves as data, chosen by distance, phase, weight and cooldown |
| `wave.lua` | A blow through the ground, to everyone around |
| `moves.lua` | The moves as data: cost, damage, reach, lunge |
| `performer.lua` | Plays a move on the animation state machine and knows when it is over |
| `critical.lua` | The blows that two share ([paired animations](animation.md#paired-animations)): a stab in the back, a riposte at a broken guard, and the boss running its blade through whoever it catches, to lift them on it and throw them down |
| `duelist.lua` | The body they all share; `player.lua`, `guard.lua` and `boss.lua` only decide what to do |
| `feedback.lua` | Hit stop, camera and gamepad shake, sparks, dust, sounds |

What outlives a fight is in `scripts/world/checkpoint.lua`: where the player comes back to, and what a rest brings back. The
last bonfire used is kept in save slot 1, also when its area is not loaded. A dead guard writes `dead` in its saved state, so
it is still lying there after its area is streamed out and in; the guards have `"respawn": true` in the scene, and
`save.respawn()`, called when the player rests or dies, forgets it for all of them, loaded or not. The boss has no `"respawn"`: beaten, it is gone from the slot for good.

What the player can use with E is any entity tagged `usable` with a `prompt` and a `use` function: a bonfire
(`bonfire.lua`), the fog in a boss's doorway (`world/fog_gate.lua`), which wakes the boss, closes behind the player and lifts
when the boss is dead, or a [ladder](navigation.md#ladders) (`world/ladder.lua`, in the arena), which guards come up too. A
blow that staggers whoever is on it knocks them off.
