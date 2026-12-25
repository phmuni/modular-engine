# Physics and collisions

Bodies, characters, joints, layers, collision boxes. Part of the [documentation](README.md).

## Physics

[Jolt Physics](https://github.com/jrouwe/JoltPhysics) simulates entities with a `RigidBody`: static (floors, walls,
level geometry), dynamic (falls, collides, slides, bounces) or kinematic (follows its Transform and pushes what it
meets). The shape is a box, sphere, capsule, convex hull or the exact triangle mesh, sized from the model unless a size
is given, and scaled by the Transform. A `CharacterController` walks on all of it: it stays on the ground, climbs
slopes and steps, jumps and pushes dynamic bodies.

Physics runs in fixed steps. Between them, the Transforms of dynamic bodies and characters show the simulation between
its last two steps, so they move smoothly at any frame rate, at most one step late (Jolt keeps the real pose: queries
and contacts see it). `--deterministic` runs show the last step as it is. `physics.setInterpolation(false)` (C++:
`engine.physics().setInterpolation(false)`) does that too, at once; `physics.interpolation()` reads it.

```cpp
engine.entities().create("Floor").withModel("../assets/models/level.glb", {0, 0, 0})
    .withRigidBody(BodyType::Static, BodyShape::Mesh).build();
Entity crate = engine.entities().create("Crate").withModel(EngineConfig::MODEL_BOX, {0, 5, 0})
    .withRigidBody(BodyType::Dynamic, BodyShape::Box, 20.0f /* kg */).build();
Entity hero = engine.entities().create("Hero").withModel("../assets/models/hero.glb", {0, 1, 4})
    .withCharacter(0.35f /* radius */, 1.8f /* height */).build();

// Each frame
auto &character = engine.get<CharacterController>(hero);
character.move = direction * 5.0f;              // horizontal velocity it wants
if (jumpPressed && character.onGround)
    character.jump = 6.0f;                      // upward speed

engine.entity(crate).impulse({0, 200, 0});  // also velocities and forces; gravity is engine.physics().setGravity
if (auto hit = engine.physics().raycast(origin, direction, 50.0f)) { /* hit->entity, point, normal */ }
engine.physics().forEachContact<Bullet, Enemy>([&](Entity bullet, Bullet &, Entity enemy, Enemy &) { /* ... */ });
engine.physics().forEachContactEnd<Bullet, Enemy>([&](Entity bullet, Bullet &, Entity enemy, Enemy &) { /* stopped touching */ });

// Queries take QueryOptions: layers, entities to ignore, and `characters` (rays pass through characters by default)
QueryOptions options;
options.ignore = {hero};
options.characters = true;
auto hitAnything = engine.physics().raycast(origin, direction, 50.0f, options);
std::vector<Entity> near = engine.physics().overlapSphere(center, 2.0f, options);  // also overlapBox(center, half, degrees)
```

A force, impulse, velocity, gravity or character `move` that is NaN or infinite (a division by zero in a script) is ignored,
and the log says which entity it was for, once per entity and kind of value. A character's `gravityScale` counts as 1 then,
and a joint's motor and spring keep the last good number.

A contact starts once per pair of bodies, however many parts of their shapes touch, and ends when the last part lets go
(`onContactEnd(self, other)` in a Lua script, `forEachContactEnd` in C++). Bodies that rest long enough fall asleep, and
that is not the end of a contact; a body that is destroyed (or rebuilt) while touching ends without a report.

The simulation steps at a fixed 60 Hz, writes dynamic bodies' and characters' Transforms, and takes Transforms moved
by game code or the editor's gizmo as teleports; changing a `RigidBody` (or the entity's scale) rebuilds its body. Both
components are saved in scenes and edited in the Properties panel, the simulation stands still while editing, and
Stop rebuilds the bodies. [`examples/assets/scenes/physics.json`](../examples/assets/scenes/physics.json) is a small example.

### Joints

A `Joint` joins an entity's physics body to another entity's body or to the world (a Jolt constraint). Put it on the
dynamic body that should move. Angles and positions are measured from the pose the joint was built in, and moving a body
from code or the editor builds the joint again there.

| Type | For |
|---|---|
| `hinge` | turns about `axis`: a door, a wheel, a drawbridge; limits, a velocity or position motor, a spring that swings it back |
| `slider` | moves along `axis`: a drawer, an elevator, a portcullis; the same limits and motors |
| `fixed` | welded at the anchor |
| `distance` | keeps two points between `minDistance` and `maxDistance`: a rod, a rope, a bungee (`springFrequency`) |
| `configurable` | each of the six degrees of freedom `locked`, `limited` or `free` (a ball joint by default); no motor |

```lua
self:setJoint({ type = "hinge", target = "DoorFrame", anchor = vec3(-0.5, 0, 0), axis = vec3(0, 1, 0),
                limits = true, min = -110, max = 0, motor = "position", motorTarget = 0, springFrequency = 2 })
self:setJoint({ type = "fixed", target = "Wall", breakForce = 4000 })   -- breaks one step past 4000 N
function onJointBroken(self, force, torque) sound.playAt("sounds/crack.wav", self.position) end
print(self:jointAngle(), self:isJointBroken())
```

A motor pushes at most `maxMotorForce` (100000 by default), so a blocked motor stalls instead of passing through what is in
its way. `breakForce` and `breakTorque` (0: never) break any joint; `onJointBroken` is called on the owner's script only,
and `setJoint` builds it again. The rest: `removeJoint`, `hasJoint`, `jointPosition`, `setJointMotorSpeed`,
`setJointMotorTarget`, `stopJointMotor`, and `collideConnected`. [`examples/assets/scenes/joints.json`](../examples/assets/scenes/joints.json)
has examples of each kind.

### Collision layers

Everything collides with everything until layers say otherwise. A layer is a name; each `RigidBody`,
`CharacterController` and `Collision` is on one (`layer`, "default" unless set), and a matrix says which pairs of layers
interact, so bullets can pass the player or enemies stop pushing each other. There are seven layers from the start
("default", "static", "player", "enemy", "projectile", "trigger", "ragdoll": the bodies of a ragdoll, see
[Ragdoll](characters.md#ragdoll)) and up to 25 more a game defines, 32 in all.

```cpp
engine.physics().layers().add("water"); // another layer
engine.physics().layers().setCollide("enemy", "enemy", false); // enemies pass through each other
engine.physics().layers().setCollide("projectile", "player", false); // bullets do not hit the player
EntityDesc bullet; bullet.body = BodyType::Dynamic; bullet.layer = "projectile";
GameEntity b = engine.create("Bullet", bullet);
b.setLayer("enemy");                                       // takes effect at once, on a body that is already simulating

// Rays: only bodies on these layers (and Collision boxes, with engine.physics().raycastBoxes) are hit
const uint32_t mask = engine.physics().layers().maskOf({"enemy", "static"});
auto hit = engine.physics().raycast(origin, direction, 50.0f, nullptr, mask);
```

A project keeps its layers in `project.json`, and code and scripts can change them at run time:

```json
{ "name": "MyGame", "layers": { "names": ["water"], "ignore": [["enemy", "enemy"], ["projectile", "player"]] } }
```

```lua
physics.setLayersCollide("enemy", "enemy", false)
engine.create("Bullet", { model = "sphere", body = "dynamic", layer = "projectile" })
local hit = physics.raycast(origin, direction, 50, { layers = { "enemy", "static" } })
```

A layer is saved in scenes by its name (`"layer": "enemy"` in `RigidBody`, `CharacterController` and `Collision`), so
defining layers in another order never breaks a scene; a name nothing defines counts as "default". The layers
themselves and the matrix are also in a scene file when they are not the default (`"layers"`, in the format of
`project.json`), written as they stand when saving. The project (`project.json`, and what `setup` changes with `engine.physics().layers()`) is the
base and a scene is merged into it on load: it can add layers and switch pairs off, but not remove a layer or switch a
pair back on that the base turned off. The next scene load starts from the base again (unless code changed the layers
in between, which then become the base), so layers do not pile up; scenes without the key load as before. The
Settings panel's "Collision layers" has the matrix, with a button that writes it to `project.json`, and
the Rigid Body, Character Controller and Collision panels have a layer dropdown.

Physics keeps Jolt's static/moving broadphase split (an object layer is the collision layer times two, plus whether it
moves), so adding layers costs nothing per frame; characters use the same filters as bodies, and the `Collision` boxes
skip layer lookups entirely while every pair collides.

## Collisions

Entities with a `Collision` box (`withCollision(size)`, centered on their Transform position) can be asked what they touch. Positions are read when you ask, so move things first and then query; each pair comes once, already split by component type:

```cpp
engine.forEachCollision<Bullet, Enemy>([&](Entity shot, Bullet& bullet, Entity enemy, Enemy& data) {
    data.health -= bullet.damage;
    toDestroy.push_back(shot);  // destroy after the loop, or right away: later pairs with it are skipped
});

if (engine.entity(player).isTouching(door))
    openDoor();
```

Two static boxes (`Collision::isStatic`) are never reported, nor are boxes on layers that do not collide (see [Collision layers](#collision-layers)); `engine.physics().raycastBoxes` takes a layer mask too. Pairs are found by sorting the boxes along one axis, not by testing every pair.

`withModelCollision(fit)` sizes the box to the model's bounds as rotated and scaled, instead of a size you guess; `fit` below 1 makes a forgiving hitbox (Space Aliens' ship uses 0.6, in [`ship.lua`](../examples/assets/games/aliens/scripts/ship.lua)). The box does not rotate with the entity: after turning it a lot, call `entity.fitCollision(fit)` again.

Rays find the nearest box along a line, optionally only entities with a given component. With the distance a fast object moves in a frame, they are a swept test that thin targets cannot slip through:

Models can be picked without a `Collision` box, against their triangles (the editor's click-to-select uses it). Hits carry the surface normal:

```cpp
if (engine.input().wasMouseButtonPressed(MouseButton::Left))
    if (auto hit = engine.pickModel(engine.input().mousePosition()))
        select(hit->entity);
// Or with any ray: engine.screenRay(point) gives the camera's ray through a window point,
// engine.physics().raycastModels(origin, direction) the nearest model triangle along it (hit->point, hit->normal)
```

```cpp
if (auto hit = engine.physics().raycastBoxes<Enemy>(muzzle, forward, 100.0f))
    aimAt(hit->point);  // also hit->entity and hit->distance

// A fast bullet: test the path it flies this frame, then move it
if (auto hit = engine.physics().raycastBoxes<Enemy>(bullet.position, bullet.velocity, glm::length(bullet.velocity) * dt))
    explode(hit->entity);
```
