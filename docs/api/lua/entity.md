<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# Entity

An entity. Any other key is the entity's own Lua field (`self.speed = 5`, `other.health`), kept when the script reloads; the script's `properties` are set there too.

| Field | Type | |
| --- | --- | --- |
| `[string]` | `any` |  |
| `id` | `integer` | (read-only) |
| `valid` | `boolean` | (read-only) false once the entity was destroyed |
| `runtime` | `boolean` | (read-only) true for entities the game created while it ran (create, spawn): they are not saved with the scene in the editor, and Stop discards them |
| `name` | `string` |  |
| `saveId` | `string` | (read-only) its id in its scene file, what save slots know it by ("" for entities the game created while it ran: save games do not track those) |
| `respawns` | `boolean` | Whether save.respawn() (a bonfire rest) brings it back after the game destroyed it, its state forgotten. Without it a destroyed scene entity stays gone in that save slot. Saved in the scene; the Properties panel has it too |
| `transform` | `Transform\|nil` | (read-only) a handle that looks the component up at each use: it is an error once the entity or its Transform is gone |
| `position` | `vec3` | Without a Transform, setting it does nothing |
| `rotation` | `vec3` | In degrees |
| `scale` | `vec3` | Size factor per axis |
| `forward` | `vec3` | (read-only) -Z turned by the entity's yaw (rotation.y), on the ground (y is 0) |
| `right` | `vec3` | (read-only) The way to its right, on the ground |
| `light` | `Light\|nil` | (read-only) a handle like `transform`: an error once the entity or its Light is gone |
| `trail` | `Trail\|nil` | (read-only) its trail (see Entity:addTrail), a handle like `transform` |
| `particles` | `ParticleEmitter\|nil` | (read-only) its particle emitter (see Entity:addParticles), a handle like `transform`: an error once the entity or its emitter is gone ("the entity's ParticleEmitter is gone") |
| `script` | `Entity\|nil` | (read-only) the entity itself when it has a Script component, else nil |
| `visible` | `boolean` | (read-only) false after setVisible(false) |
| `velocity` | `vec3` | Linear velocity of its physics body |
| `angularVelocity` | `vec3` | Spin of its physics body, in degrees per second around each axis; also works on a body created this frame |
| `onGround` | `boolean` | (read-only) whether its character controller stands on the ground |
| `animationState` | `string` | (read-only) the state its animation state machine is in, "" without one (see Entity:animationLayerState for the layers) |
| `layer` | `string` | Its collision layer (see physics.addLayer), for its body, character and collision box; "default" without any. Takes effect at once, also on a body that is already simulating; a name that is no layer is a warning and changes nothing |
| `audioPlaying` | `boolean` | (read-only) its AudioSource is playing (not paused; false once a sound that does not loop ended) |
| `audioVolume` | `number` | Its AudioSource's volume, 1 is normal (0 without an AudioSource) |
| `audioPitch` | `number` | Its AudioSource's pitch, 1 is as recorded |
| `audioLoop` | `boolean` | Whether its AudioSource starts over when it ends |
| `audioOcclusion` | `boolean` | Whether walls muffle its spatial AudioSource (true by default) |

### `Entity:destroy()`

Destroys the entity. While the game runs with a save slot in use (save.useSlot), destroying an entity of a scene file is recorded in the slot: the scene comes without it from then on (until save.respawn() for entities that respawn).

### `Entity:setSavedState(key, value)`

Keeps a value for this entity in the save slot in use (a door opened, a lever pulled), there the next time its scene loads: read it back with savedState in the entity's start. nil forgets the key. Only for entities of a scene file, with a slot in use (false, with a warning, otherwise).

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `value` | `number\|string\|boolean\|table\|nil` |  |

Returns `boolean`.

### `Entity:savedState(key, fallback)`

A value setSavedState kept for this entity in the save slot in use, or `fallback`.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `fallback` | `any` (optional) |  |

Returns `any`.

### `Entity:addTag(tag)`

Gives it a tag (a label like "enemy" to find groups of entities by: engine.findTagged). An entity has each tag once. Tags are saved in the scene and prefab files, and edited in the Properties panel.

| Argument | Type | |
| --- | --- | --- |
| `tag` | `string` |  |

### `Entity:removeTag(tag)`

Takes a tag away.

| Argument | Type | |
| --- | --- | --- |
| `tag` | `string` |  |

### `Entity:hasTag(tag)`

Whether it has the tag.

| Argument | Type | |
| --- | --- | --- |
| `tag` | `string` |  |

Returns `boolean`.

### `Entity:tags()`

Its tags.

Returns `string[]`.

### `Entity:addParticles()`

Adds a particle emitter with the defaults (the one it has, unchanged) and returns it.

Returns `ParticleEmitter`.

### `Entity:removeParticles()`

Takes its particle emitter off, particles and all.

### `Entity:burst(count)`

Emits `count` particles at once, from where the entity is, whether its emitter is active or not (an emitter with `active = false` only bursts: explosions, sparks). Stops at `maxParticles`. Does nothing without an emitter.

| Argument | Type | |
| --- | --- | --- |
| `count` | `integer` |  |

### `Entity:clearParticles()`

Removes every live particle (an active emitter goes on emitting).

### `Entity:addTrail()`

Adds a trail, a ribbon behind an edge that moves (the one it has, unchanged), and returns it. With a hitbox its edge is the hitbox's: the blade.

Returns `Trail`.

### `Entity:removeTrail()`

Takes its trail off, ribbon and all.

### `Entity:has(component)`

Whether it has an engine component: "Model", "RigidBody", "CharacterController", "Light", "Camera", "Animator", "Script", "Transform", "AudioSource", "ReverbZone", "Skybox", "Cubemap", "LightProbeVolume", "Lightmap", "Decal", "Collision", "ParticleEmitter", "Trail", "Hitbox", "Hurtboxes", "Ragdoll", "SpringBones", "Behavior", "Parent" or "Hidden", or a game component registered in C++ (by the name it was registered with).

| Argument | Type | |
| --- | --- | --- |
| `component` | `string` |  |

Returns `boolean`.

### `Entity:parent()`

Its parent, or nil.

Returns `Entity|nil`.

### `Entity:setParent(parent)`

Makes `parent` its parent (nil for none); false when the engine refuses.

| Argument | Type | |
| --- | --- | --- |
| `parent` | `Entity\|nil` |  |

Returns `boolean`.

### `Entity:children()`

Its children.

Returns `Entity[]`.

### AttachOptions

Options for Entity:attachTo. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `offset` | `vec3` (optional) | Position relative to the bone. Defaults to vec3(0) |
| `rotation` | `vec3` (optional) | Euler angles in degrees relative to the bone. Defaults to vec3(0) |
| `scale` | `vec3` (optional) | Scale relative to the bone (its own scale when left out) |
| `keepWorld` | `boolean` (optional) | Keep its current place in the world instead of snapping to the bone. Defaults to false |

### SocketOptions

Where `engine.create{ socket = ... }` puts the new entity: on a bone of `target`'s skeleton.

| Field | Type | |
| --- | --- | --- |
| `target` | `Entity` | The animated entity (or one above it): the bone is looked up in its skeleton, or in the first animated model below it |
| `bone` | `string` | Name of the bone, as Entity:bones lists them |
| `offset` | `vec3` (optional) | Position relative to the bone (the same as `position` in the description) |
| `rotation` | `vec3` (optional) | Euler angles in degrees relative to the bone |
| `scale` | `vec3` (optional) | Scale relative to the bone |

### `Entity:attachTo(target, bone, options)`

Makes it follow a bone of `target`'s skeleton (or of the first animated model below `target`), snapping to the bone (plus `offset` and `rotation`) unless `keepWorld` is true: a sword on `"hand.r"`, a shield on `"hand.l"`, a helmet on `"head"`. Pass `nil` (or call Entity:detach) to let go, keeping its current place in the world.

| Argument | Type | |
| --- | --- | --- |
| `target` | `Entity\|nil` |  |
| `bone` | `string` (optional) |  |
| `options` | `AttachOptions` (optional) |  |

Returns `boolean`.

### `Entity:detach()`

Lets go of its parent or bone, keeping its current place in the world.

### `Entity:attachedBone()`

The name of the bone it is attached to ("" when not attached to a bone).

Returns `string`.

### `Entity:bones()`

The names of the bones in its skeleton (or in the first animated model below it); empty without one.

Returns `string[]`.

### `Entity:setColor(color, part)`

Paints its model one solid color (0-1 per channel).

| Argument | Type | |
| --- | --- | --- |
| `color` | `vec3` |  |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:color()`

The color of its model's first part (white without a model).

Returns `vec3`.

### `Entity:run(fn)`

Runs a function as a coroutine that can `wait`, and ends it when the entity is destroyed: `self:run(function() wait(1) self:setColor(vec3(1, 0, 0)) wait(0.5) self:destroy() end)`. It starts at once, up to its first wait. Waits follow game time (time scale and pause). An error inside is reported on screen like any script error, and ends the coroutine.

| Argument | Type | |
| --- | --- | --- |
| `fn` | `fun()` |  |

Returns `integer` handle For engine.stop.

### `Entity:setEmission(color, strength, part)`

Makes its model glow with a color.

| Argument | Type | |
| --- | --- | --- |
| `color` | `vec3` |  |
| `strength` | `number` (optional) | Defaults to 1 |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:setVisible(visible, part)`

Shows or hides it (and its model's shadow), or a single part of its model.

| Argument | Type | |
| --- | --- | --- |
| `visible` | `boolean` |  |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the whole entity without it |

### `Entity:isVisible(part)`

Whether the entity (or a part of its model) is visible.

| Argument | Type | |
| --- | --- | --- |
| `part` | `integer\|string` (optional) | A submesh number (from 0) or part name; the whole entity without it |

Returns `boolean`.

### `Entity:setTexture(slot, path, part)`

Puts an image on its model (a part of the material).

| Argument | Type | |
| --- | --- | --- |
| `slot` | `"diffuse"\|"normal"\|"emission"\|"metallicRoughness"\|"occlusion"\|"height"` | "metallicRoughness" is a glTF-style map (G = roughness, B = metallic; they multiply setRoughness / setMetallic); "occlusion" reads R (an ORM map can be both); "height" reads R (white high, black setHeightScale below) and gives the surface depth with the standard shader |
| `path` | `string` | Relative to assets/ ("textures/brick.png") |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:setMetallic(metallic, part)`

How metallic its model is, from 0 (a dielectric, the default) to 1 (a metal, which tints its reflections with the base color).

| Argument | Type | |
| --- | --- | --- |
| `metallic` | `number` | 0 to 1 |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:setRoughness(roughness, part)`

How rough its model's surface is, from 0 (a mirror) to 1 (completely matte). Defaults to 0.5.

| Argument | Type | |
| --- | --- | --- |
| `roughness` | `number` | 0 to 1 |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:setUnlit(unlit, part)`

Shows its model (or only the part) at its color alone, with no lights, shadows or reflections: a black one is a void.

| Argument | Type | |
| --- | --- | --- |
| `unlit` | `boolean` |  |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:setScreenReflections(enabled, part)`

Enables or disables screen-space reflections on a transparent part (true by default).

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |
| `part` | `integer\|string` (optional) | Submesh index or part name; omit for every part |

### `Entity:setRefraction(refraction, part)`

Sets the refraction strength (0 to 1, default 0) on a transparent part; bends what is behind it using the opaque color and depth copy.

| Argument | Type | |
| --- | --- | --- |
| `refraction` | `number` |  |
| `part` | `integer\|string` (optional) | Submesh index or part name; omit for every part |

### `Entity:setHeightScale(scale, part)`

Sets how deep a "height" texture makes the surface look, in texture coordinates (0 to 0.2, default 0.02; 0 turns it off). Standard shader only: not on parts with a custom shader or an alpha cutout.

| Argument | Type | |
| --- | --- | --- |
| `scale` | `number` |  |
| `part` | `integer\|string` (optional) | Submesh index or part name; omit for every part |

### `Entity:fitCollision(fit, isStatic)`

Sizes its Collision box (made if it has none) to its model, as rotated and scaled now. Call it again after changing the rotation or scale a lot: the box itself does not rotate.

| Argument | Type | |
| --- | --- | --- |
| `fit` | `number` (optional) | Scales the box around its center: below 1 for forgiving hitboxes, above 1 for generous ones. Defaults to 1 |
| `isStatic` | `boolean` (optional) | A box that never moves counts only against moving ones. Defaults to false |

### `Entity:isTouching(other)`

Whether its Collision box overlaps the other's now (the boxes `collision = true` in engine.create makes, or fitCollision). Positions are as they are when called, so move, then ask. For physics bodies there is onContact.

| Argument | Type | |
| --- | --- | --- |
| `other` | `Entity\|nil` |  |

Returns `boolean`.

### HitboxOptions

Options for Entity:setHitbox (and `hitbox` in engine.create). Omitted endpoints are fitted along the entity's Model.

| Field | Type | |
| --- | --- | --- |
| `start` | `vec3` (optional) | Base of the blade capsule, in the entity's own space |
| `tip` | `vec3` (optional) | Tip of the blade capsule, in the entity's own space |
| `radius` | `number` (optional) | Radius of the capsule, in the entity's own space (scales with the entity) |
| `characters` | `boolean` (optional) | Hit CharacterControllers (enemies, the player) as well as physics bodies. Defaults to true |
| `layers` | `string[]` (optional) | Only bodies on these collision layers count; every layer without it |
| `ignore` | `Entity` (optional) | Extra entity (and its children) to skip; the weapon's own parent hierarchy is always skipped |

### `Entity:setHitbox(options)`

Gives it a swept capsule hitbox along its blade (fitted to its Model when `start`, `tip` or `radius` are left out).

| Argument | Type | |
| --- | --- | --- |
| `options` | `HitboxOptions` (optional) |  |

### `Entity:removeHitbox()`

Removes its hitbox.

### `Entity:hasHitbox()`

Whether it has a hitbox.

Returns `boolean`.

### `Entity:fitHitbox()`

Sizes its hitbox capsule along the longest axis of its Model.

### `Entity:sweep(active)`

Sweeps its hitbox from the blade's previous pose to its current one (translation and rotation alike) while `active` is true, returning each target struck for the first time in this swing (`RaycastHit`: `entity`, `point`, `normal`, `distance`). Passing `false` ends the swing so the next window can hit them again. One that has hurtboxes (Entity:setHurtboxes) is hit on the capsules of its bones instead of its character capsule, and the hit has the `bone` (damage by body part: "head", a hand...).

| Argument | Type | |
| --- | --- | --- |
| `active` | `boolean` (optional) | Defaults to true |

Returns `RaycastHit[]`.

### `Entity:resetHitbox()`

Clears the current swing's hit list and previous blade pose so the next sweep starts fresh.

### `Entity:setMaterial(path, part)`

Gives a part the shared material of a material file (assets/materials/\*.mat.json: a shader with its values, the color, the textures and the PBR values). Every part using the file shows a change to it; changing this part afterwards (setColor, setShader...) gives this entity its own copy. A file that cannot be read is a warning.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` (optional) | Relative to assets/ ("materials/brick.mat.json"); nil or "" gives back the model file's own material |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

Returns `boolean` set Whether the material was set.

### `Entity:material(part)`

The material file a part uses or was copied from ("" for the model file's own material).

| Argument | Type | |
| --- | --- | --- |
| `part` | `integer\|string` (optional) | A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default |

Returns `string`.

### `Entity:setShader(path, part)`

Draws a part (or all of them) of its model with a custom surface shader: a .glsl file with a `void surface(inout Surface s)` and/or `void vertex(inout VertexData v)` function that the engine adds to its lit shader, so lights, shadows and fog still apply (see docs/materials.md of the engine, "Custom surface shaders"; examples in shaders/examples/). Only this entity changes, not others made from the same model. A file that does not compile is logged with its name and the model keeps the standard shader.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` (optional) | Relative to assets/ ("shaders/examples/water.glsl"); nil or "" is back to the standard shader |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:shader(part)`

The shader file a part uses ("" for the standard shader).

| Argument | Type | |
| --- | --- | --- |
| `part` | `integer\|string` (optional) | A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default |

Returns `string`.

### `Entity:setShaderParam(name, value, part)`

Gives one of its custom shader's parameters a value (set the shader first). A name the shader does not declare, or a value of the wrong kind, is a warning. texture path relative to assets/ for a Texture

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` | The name in the .glsl file's `struct Params` |
| `value` | `number\|vec3\|number[]\|string` | A number for a float; a vec3 or a table of 2, 3 or 4 numbers for a vecN; a |
| `part` | `integer\|string` (optional) | Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it |

### `Entity:shaderParam(name, part)`

A custom shader parameter's value on a part: what was set, or the file's default. Floats come back as numbers, vec3 as a vec3, vec2 and vec4 as tables of numbers, textures as their path; nil for a name the shader does not have.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `part` | `integer\|string` (optional) | A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default |

Returns `number|vec3|number[]|string|nil`.

### `Entity:impulse(impulse)`

Adds an impulse to its physics body.

| Argument | Type | |
| --- | --- | --- |
| `impulse` | `vec3` |  |

### `Entity:force(force)`

Adds a force to its physics body for this frame (N): call it every frame to keep pushing, with no need of dt.

| Argument | Type | |
| --- | --- | --- |
| `force` | `vec3` |  |

### `Entity:torque(torque)`

Adds a torque to its physics body for this frame only (N\*m, about each axis): call it every frame to keep spinning it up.

| Argument | Type | |
| --- | --- | --- |
| `torque` | `vec3` |  |

### `Entity:angularImpulse(impulse)`

Adds an angular impulse to its physics body now (N\*m\*s): an immediate spin.

| Argument | Type | |
| --- | --- | --- |
| `impulse` | `vec3` |  |

### `Entity:impulseAt(impulse, point)`

Adds an impulse at a world point instead of the center of mass (N\*s): the body moves and spins, as an off-center hit does.

| Argument | Type | |
| --- | --- | --- |
| `impulse` | `vec3` |  |
| `point` | `vec3` |  |

### `Entity:forceAt(force, point)`

Adds a force at a world point instead of the center of mass, for this frame (N): the body moves and spins.

| Argument | Type | |
| --- | --- | --- |
| `force` | `vec3` |  |
| `point` | `vec3` |  |

### `Entity:setJoint(options)`

Joins its physics body to another entity's body or to the world with a joint (a Jolt constraint), replacing the one it has. Put it on the dynamic body that should move: a wall on a hinge, a door, a platform on a rail, a pendulum. Angles and positions (limits, motor, jointAngle) are measured from the pose the joint was built in. See JointOptions.

| Argument | Type | |
| --- | --- | --- |
| `options` | `JointOptions` |  |

### `Entity:removeJoint()`

Takes its joint off; the body moves freely again.

### ReverbZoneOptions

| Field | Type | |
| --- | --- | --- |
| `preset` | `"small"\|"room"\|"bathroom"\|"hall"\|"cave"` (optional) | Sets roomSize, damping, wet and width first; the other keys override it |
| `radius` | `number` (optional) | Meters around the entity's position (default 10) |
| `blendDistance` | `number` (optional) | The reverb fades in over this distance inside the edge (default 4) |
| `priority` | `integer` (optional) | Where zones overlap, the higher one is laid over the lower (default 0) |
| `roomSize` | `number` (optional) | 0..1, how long the tail lasts (default 0.6) |
| `damping` | `number` (optional) | 0..1, how fast the highs die out (default 0.5) |
| `wet` | `number` (optional) | 0..1, how loud the reverb is (default 0.3) |
| `width` | `number` (optional) | 0..1, stereo spread of the tail (default 1) |

### `Entity:setReverbZone(options)`

Makes sound effects echo while the listener (the camera) is inside a sphere around this entity, replacing the zone it has. Without options, the default zone. Music is not reverberated.

| Argument | Type | |
| --- | --- | --- |
| `options` | `ReverbZoneOptions` (optional) |  |

### `Entity:removeReverbZone()`

Takes its reverb zone off.

### `Entity:hasJoint()`

Whether it has a joint (built or still waiting for its target).

Returns `boolean`.

### `Entity:isJointBroken()`

Whether its joint broke (past its breakForce or breakTorque). setJoint builds it again, even with the same values; setJointMotorSpeed and setJointMotorTarget leave it broken.

Returns `boolean`.

### `Entity:jointAngle()`

The hinge's current angle in degrees from the pose it was built in (-180 to 180, turning right-handed about its axis); 0 without a built hinge.

Returns `number`.

### `Entity:jointPosition()`

The slider's current position in units from the pose it was built in; 0 without a built slider.

Returns `number`.

### `Entity:setJointMotorSpeed(speed)`

Makes its joint's motor keep this speed up (degrees per second for a hinge, units per second for a slider), limited by maxMotorForce. Warns without a joint.

| Argument | Type | |
| --- | --- | --- |
| `speed` | `number` |  |

### `Entity:setJointMotorTarget(target)`

Makes its joint's motor go to this angle (degrees, hinge) or position (units, slider) and hold it, as a spring (see springFrequency). Warns without a joint.

| Argument | Type | |
| --- | --- | --- |
| `target` | `number` |  |

### `Entity:stopJointMotor()`

Switches its joint's motor off: the hinge or slider moves freely (apart from limits).

### `Entity:moveTo(point)`

Sends a NavAgent (a component of the scene, see docs/navigation.md of the engine, "Enemies and navigation agents") to the walkable ground nearest to the point, within a unit: it plans its way over the navigation map (nav.build) and walks it, around walls and the other agents, with its character controller when it has one. Call it again to change the target (every few tenths of a second is fine for a chase). False, and the agent stays as it was, when there is no map or no ground near the point, or the entity has no NavAgent (a warning).

| Argument | Type | |
| --- | --- | --- |
| `point` | `vec3` |  |

Returns `boolean`.

### `Entity:stopMoving()`

Makes a NavAgent stop and forget where it was going; its agentState is "idle".

### `Entity:agentState()`

What a NavAgent is doing: "idle" (nowhere to go), "moving", "arrived" (within its stoppingDistance of the target) or "unreachable" (no way to the target: it goes to the nearest point it can reach, and stays "unreachable").

Returns `"idle"|"moving"|"arrived"|"unreachable"`.

### `Entity:agentVelocity()`

The velocity a NavAgent walks with, on the ground (y is 0): feed its length to an animation's `speed`.

Returns `vec3`.

### `Entity:setAgentSpeed(speed)`

Changes a NavAgent's maxSpeed, in units per second.

| Argument | Type | |
| --- | --- | --- |
| `speed` | `number` |  |

### `Entity:setBehavior(path)`

Gives it the behavior tree that decides what it does (see docs/ai.md of the engine), "ai/guard.behavior.json", instead of the one it has; "" takes it off. What it was doing ends, and it keeps its memory.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |

### `Entity:behavior()`

The file of its behavior tree, or "".

Returns `string`.

### `Entity:enableBehavior(enabled)`

Stops its behavior tree (what it was doing ends at once), or lets it begin again, from the root.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `Entity:behaviorEnabled()`

Returns `boolean`.

### `Entity:memory(name)`

What it remembers under that name: what the fields of its behavior tree read as "$name". Nil when there is nothing, or the entity it remembered is gone.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean|number|string|vec3|Entity|nil`.

### `Entity:setMemory(name, value)`

Makes it remember something, for its behavior tree; nil forgets it. False, with a warning, when the entity has no behavior tree or the number is not finite.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `value` | `boolean\|number\|string\|vec3\|Entity\|nil` |  |

Returns `boolean`.

### NavLinkOptions

| Field | Type | |
| --- | --- | --- |
| `type` | `"jump"\|"climb"\|"walk"` (optional) | An arc, a ladder at half the agent's speed or a straight line at its speed (default "jump") |
| `to` | `vec3` (optional) | The far end, in the entity's own space (default 3 units ahead). The near end is the entity's position |
| `bidirectional` | `boolean` (optional) | Off: only from the entity to `to` (default true) |
| `radius` | `number` (optional) | How far from each end the walkable ground may be (default 0.6) |
| `jumpHeight` | `number` (optional) | Of a jump: how far above the higher end the arc goes (default 0.5) |
| `ledge` | `number` (optional) | Of a climb: the last of the way, on the level over the edge at the top; the ladder leans when its ends are farther apart (default 1) |
| `duration` | `number` (optional) | Seconds the crossing takes; 0 (the default) works it out from the distance and the agent's speed |
| `manual` | `boolean` (optional) | The agent's script moves it across, see onNavLink (default false) |
| `enabled` | `boolean` (optional) | Off: no path goes over it (default true) |

### `Entity:setNavLink(options)`

Makes this entity a link of the navigation map, replacing the one it has: agents (and nav.path) go from it to `to` where the ground does not lead, a ledge, a gap or a ladder. The part of the map it is in is made again.

| Argument | Type | |
| --- | --- | --- |
| `options` | `NavLinkOptions` |  |

### `Entity:removeNavLink()`

Takes its link off.

### `Entity:navLink()`

The link this NavAgent is crossing now (from onNavLink's "start" to its "end"), or the ladder it climbs, or nil.

Returns `Entity?`.

### `Entity:finishNavLink()`

Ends this NavAgent's crossing of a link where it is now: how a script says it is over a `manual` one. One that climbs a ladder lets go of it. False when it is on none.

Returns `boolean`.

### `Entity:climb(ladder, reach)`

For a character that is no NavAgent, the player's: gets on the ladder, an entity with a "climb" link (setNavLink), at the nearest place of it: at its foot, from the top or in the middle of a fall. Then setClimbSpeed takes it up and down, and it comes off by itself at either end. Meanwhile `move` does nothing, it does not fall and it faces the ladder; `jump` leaps off, finishNavLink lets go, and onNavLink tells of the start and the end. It needs no navigation map. False when it cannot now: too far, limp, in a pair, on a link, the ladder is off, or somebody is on that part of it.

| Argument | Type | |
| --- | --- | --- |
| `ladder` | `Entity` |  |
| `reach` | `number` (optional) | The farthest the ladder may be from its feet (default 1.5) |

Returns `boolean`.

### `Entity:setClimbSpeed(speed)`

How fast it climbs the ladder it is on: up, or down when negative, in units per second. It stays set; 0 as it gets on.

| Argument | Type | |
| --- | --- | --- |
| `speed` | `number` |  |

### Climbing

| Field | Type | |
| --- | --- | --- |
| `height` | `number` | How far up the ladder it is, along it |
| `length` | `number` | How long the ladder is |
| `speed` | `number` | How fast it goes up now, or down when negative; 0 when somebody is in its way |
| `over` | `boolean` | It is getting on, or going over the edge at the top, which it does by itself |

### `Entity:climbing()`

Where it is on the ladder it climbs, for its animation; nil when it is on none. An agent on its way over a "climb" link has it too.

Returns `Climbing?`.

### `Entity:canSee(target, options)`

Whether it sees the target: the target is within `range` of its eye, inside its field of view on the ground (centered on where it faces, see Entity.forward), and a physics raycast from its eye to the target's position hits nothing (walls, floors and crates block it; both entities' own bodies and sensors do not). Meant for scripts of enemies, once a few times a second.

| Argument | Type | |
| --- | --- | --- |
| `target` | `Entity` |  |
| `options` | `SightOptions` (optional) |  |

Returns `boolean`.

### `Entity:distanceTo(other)`

The straight distance between the positions of the two entities.

| Argument | Type | |
| --- | --- | --- |
| `other` | `Entity` |  |

Returns `number`.

### SightOptions

Options for Entity:canSee. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `range` | `number` (optional) | How far it sees. Defaults to 20 |
| `angle` | `number` (optional) | The width of its field of view, in degrees, centered on where it faces. Defaults to 120 |
| `eyeHeight` | `number` (optional) | How far above its position its eye is (a character's position is its middle). Defaults to 0.6 |

### `Entity:move(velocity)`

Sets the velocity its character controller walks with.

| Argument | Type | |
| --- | --- | --- |
| `velocity` | `vec3` |  |

### `Entity:jump(speed)`

Makes its character controller jump with this speed.

| Argument | Type | |
| --- | --- | --- |
| `speed` | `number` |  |

### `Entity:play(clip, fade, loop)`

Plays an animation clip. The second argument is the fade in seconds, or a table of options: `{ fade = 0.2, loop = true, rootMotion = true }`. `rootMotion` (true, or `{ scale = 1, rotation = false }`) makes the clip's root bone move the character instead of the mesh: see docs/animation.md of the engine, "Root motion".

| Argument | Type | |
| --- | --- | --- |
| `clip` | `string` |  |
| `fade` | `number\|table` (optional) | Seconds to blend from the current clip (defaults to 0.2), or `{ fade, loop, rootMotion }` |
| `loop` | `boolean` (optional) | Defaults to true |

### `Entity:clips()`

The names of its animation clips.

Returns `string[]`.

### AddClipsOptions

| Field | Type | |
| --- | --- | --- |
| `name` | `string` (optional) | Names the clip of a file that has only one |
| `bones` | `table<string, string\|false>` (optional) | Which of this model's bones each of the file's is, where names do not say (false: none) |

### `Entity:addClips(file, options)`

Gives its model the animation clips of another glTF file (a pack of animations): one of the same rig, or of another humanoid. Every entity of the model has them from then on. A clip whose name the model already has is not added. Reads the file at once: call it while loading, or name it in `<model>.import.json` (`{ "animations": ["models/pack.glb"] }`).

| Argument | Type | |
| --- | --- | --- |
| `file` | `string` | Relative to assets/ |
| `options` | `AddClipsOptions` (optional) |  |

Returns `boolean` added False when the model is not animated, or the file has no clip for its bones.

### `Entity:setAnimator(path)`

Gives it the animation state machine in a JSON file (relative to assets/, e.g. "animators/tentacle.json"; the format is in docs/animation.md of the engine) and starts it in its default state. States play clips, parameters and transitions between states cross-fade. A missing or invalid file is logged and the machine does nothing; "" removes the machine. Calling Entity:play on an entity with a machine takes over until the machine changes state.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |

### `Entity:animationLayerState(layer)`

The state one of its animation state machine's layers is in. "base" or "" is the top-level states, the same as `entity.animationState`; "" for a name the file has no layer of, and without a machine. Animation layers play their own states on top of the base, on the bones their mask lets through (see docs/animation.md of the engine, "Animation layers").

| Argument | Type | |
| --- | --- | --- |
| `layer` | `string` |  |

Returns `string`.

### `Entity:inAnimationWindow(name)`

Whether a window of its animation state machine's events with that name is open, in any layer: true from the "begin" event until the "end" one (the onAnimationEvent for a "begin" sees true, the one for an "end" sees false). False without a machine. For a script that is not the machine's to poll, e.g. a parent of the model.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `Entity:rootMotionActive()`

Whether root motion moves it: it is the model whose animation state (or play) has root motion, or the character that one moves (the nearest CharacterController up its parents). While it does, what a script or a NavAgent sets with `move` is replaced by the animation's.

Returns `boolean`.

### `Entity:rootMotionDelta()`

What root motion moved it by in the last physics step, in world space (zero when it is not active).

Returns `vec3`.

### LookAtOptions

| Field | Type | |
| --- | --- | --- |
| `weight` | `number` (optional) | 0 to 1: how much of the turn it takes (1) |
| `maxAngle` | `number` (optional) | degrees the bones may turn in all, away from where the animation has them (70) |
| `speed` | `number` (optional) | how fast it follows, 1/s: the turn eases in, and out when it is let go (8) |
| `bones` | `string[]` (optional) | the bones that turn, root first, sharing the turn (the chest and the head) |
| `offset` | `vec3` (optional) | added to the target, to aim at an entity's head and not its middle |

### `Entity:lookAt(target, options)`

Turns the bones of the entity's skeleton (its model, or the first one below it) toward `target` after the animation: a world point, or an entity (followed as it moves). `nil` lets go, easing out. A skeleton without the bones ignores it.

| Argument | Type | |
| --- | --- | --- |
| `target` | `vec3\|Entity\|nil` |  |
| `options` | `LookAtOptions` (optional) |  |

### `Entity:isLookingAt()`

Whether it is turning toward something (not while easing out after `lookAt(nil)`).

Returns `boolean`.

### RagdollOptions

| Field | Type | |
| --- | --- | --- |
| `impulse` | `vec3` (optional) | a push when going limp (the killing blow), in kg \* units/s |
| `at` | `vec3` (optional) | where in the world the push lands (the middle of the chest) |
| `blendBack` | `number` (optional) | turning off: seconds to blend from the ragdoll's pose to the animation's (0: at once). Not given: the entity's RagdollSettings.blendBack, or 0 without settings |

### `Entity:ragdoll(on, options)`

Makes the character go limp and fall by physics (`true`), or gets it up again (`false`): the pose blends back to the animation over `blendBack` seconds, with the character standing where the hips ended. The entity is the character (with the CharacterController), its animated model, or a parent of them. Returns false when there is no animated model to do it to. Nothing of it is saved.

| Argument | Type | |
| --- | --- | --- |
| `on` | `boolean` |  |
| `options` | `RagdollOptions` (optional) |  |

Returns `boolean`.

### `Entity:isRagdoll()`

Whether the ragdoll's bodies are there (not while the pose is blending back).

Returns `boolean`.

### PairOptions

| Field | Type | |
| --- | --- | --- |
| `state` | `string` (optional) | the state of its animation state machine that it plays, from the start |
| `clip` | `string` (optional) | or else a clip of its model. Neither: it goes on with what it plays |
| `targetState` | `string` (optional) | the same for the target |
| `targetClip` | `string` (optional) |  |
| `offset` | `vec3` (optional) | where the target is, as seen by this entity: -z is ahead, and y how much higher its feet are: other than 0, the one that goes to its place is held up in the air (vec3(0, 0, -1)) |
| `bone` | `string` (optional) | a bone of the one who stays that the other is held by: its middle goes wherever the bone does, up in the air too. `offset` is then from the bone, in its axes and scale (vec3(0)) |
| `turn` | `number` (optional) | degrees the target is turned from the way this entity faces: 180 face to face, 0 its back to it (180) |
| `bringTarget` | `boolean` (optional) | the target goes to its place, instead of this entity (false) |
| `blend` | `number` (optional) | seconds it takes to get there (0.15) |
| `fade` | `number` (optional) | seconds the animations take to come in (0.1) |
| `hold` | `boolean` (optional) | false: once in place each goes where its own root motion takes it (true) |

### `Entity:pair(target, options)`

Two characters in one animation: a backstab, a riposte, a grab. Both begin their side of it, this one goes to its place beside `target`, and they stay so until either's state or clip is over: nothing else moves or turns them meanwhile, and they do not push each other. Their scripts get onPairEnded(self, other, broken). False when they cannot now: one is gone, limp, on a NavLink or in another pair; or, with a warning, when a state or a clip is not there. How near they must be, and who may do it to whom, is the game's to check first.

| Argument | Type | |
| --- | --- | --- |
| `target` | `Entity` |  |
| `options` | `PairOptions` (optional) |  |

Returns `boolean`.

### `Entity:stopPair()`

Lets both go before their animations are over; what they play goes on.

### `Entity:pairedWith()`

The other one of the pair it is in, or nil.

Returns `Entity?`.

### TeleportOptions

| Field | Type | |
| --- | --- | --- |
| `rotation` | `vec3` (optional) | its rotation there, in degrees (not given: it keeps its own) |
| `wait` | `boolean` (optional) | false: only move, even while a world streams (default true) |

### `Entity:teleport(position, options)`

Sends the entity somewhere else in the world (a bonfire warp, a door, a respawn): its position (and rotation), with no speed left from a fall or a run. While a world streams (see `streaming`), the game then holds until the areas around the destination are loaded, whatever the streaming focus is: the game clock stops (scripts get a delta of 0, nothing falls), the loading screen (ui.loadingScreen) shows when it takes longer than its delay, and onTeleported is called when it is over (engine.isTeleporting is true until then). Without streaming it only moves, and onTeleported is called at once. A teleport while another waits replaces it. A place in another scene that is not an area of the world is engine.loadScene's job, with the entity placed in onSceneLoaded.

| Argument | Type | |
| --- | --- | --- |
| `position` | `vec3` |  |
| `options` | `TeleportOptions` (optional) |  |

Returns `boolean` ok false when the entity is gone.

### RagdollSettings

Options for Entity:setRagdollSettings (and `ragdoll` in engine.create): the character's ragdoll settings (docs/characters.md of the engine, "Ragdoll").

| Field | Type | |
| --- | --- | --- |
| `asset` | `string` (optional) | A ragdoll file under assets/ (e.g. "ragdolls/boss.json") instead of the model's own, so characters sharing a model can differ. Defaults to the model's own |
| `massScale` | `number` (optional) | Multiplies the mass of every body. Defaults to 1 |
| `startLimp` | `boolean` (optional) | Goes limp as soon as the game runs (a corpse placed in the level). Defaults to false |
| `blendBack` | `number` (optional) | Seconds the get-up blend takes when ragdoll(false) is given no blendBack. Defaults to 0.5 |
| `hurtboxes` | `boolean` (optional) | Where the switch was before Entity:setHurtboxes: true adds the hurtboxes as fitted (unless it has them), false removes them |

### `Entity:setRagdollSettings(settings)`

Adds or updates the character's ragdoll settings. The component sits on the character or its model; without it a character still goes limp from script, with the defaults.

| Argument | Type | |
| --- | --- | --- |
| `settings` | `RagdollSettings` |  |

### `Entity:removeRagdollSettings()`

Removes the character's ragdoll settings.

### HurtboxOptions

What one bone's hurtbox has of its own. With `start` and `tip` it is a capsule set by hand in place of the one fitted to the mesh.

| Field | Type | |
| --- | --- | --- |
| `enabled` | `boolean` (optional) | false: weapons pass through the bone. Defaults to true |
| `start` | `vec3` (optional) | One end of the capsule, in the bone's own space, in the model's units (goes with `tip`) |
| `tip` | `vec3` (optional) | Its other end |
| `radius` | `number` (optional) | Its radius (goes with `start` and `tip`). Defaults to 0.1 |

### HurtboxesOptions

Options for Entity:setHurtboxes (and `hurtboxes` in engine.create).

| Field | Type | |
| --- | --- | --- |
| `scale` | `number` (optional) | How thick all of them are, against their fit to the mesh. Defaults to 1 |
| `bones` | `table<string, HurtboxOptions\|boolean>` (optional) | By bone name; false turns the bone off. A bone not named is as fitted |

### `Entity:setHurtboxes(options)`

Weapons (Entity:sweep) hit a capsule on each bone of its animated model, fitted to the mesh and posed by the animation, instead of its character capsule or body, and the hit says which (`bone`): docs/characters.md of the engine, "Hurtboxes". Any skeleton will do, not only a humanoid's. Replaces the ones it had; without options they are as fitted.

| Argument | Type | |
| --- | --- | --- |
| `options` | `HurtboxesOptions` (optional) |  |

### `Entity:removeHurtboxes()`

Removes its hurtboxes: weapons hit its character capsule or body again.

### `Entity:setHurtboxEnabled(bone, enabled)`

Turns one bone's hurtbox off (behind a shield, a part that is gone) or on again. False without hurtboxes or without that bone.

| Argument | Type | |
| --- | --- | --- |
| `bone` | `string` |  |
| `enabled` | `boolean` |  |

Returns `boolean` ok.

### `Entity:isHurtboxEnabled(bone)`

Whether the bone has a hurtbox that weapons hit.

| Argument | Type | |
| --- | --- | --- |
| `bone` | `string` |  |

Returns `boolean`.

### `Entity:hurtboxBones()`

The names of the bones that have a hurtbox (ones that are off too), whether or not setHurtboxes was called; empty without an animated model.

Returns `string[]`.

### SpringColliderOptions

A sphere (tail == offset) or capsule (offset to tail) collider attached to a bone of the same skeleton, in that bone's space.

| Field | Type | |
| --- | --- | --- |
| `bone` | `string` (optional) | Skeleton bone name to attach the collider to |
| `offset` | `vec3` (optional) | Start point in the bone's space (model units). Defaults to vec3(0, 0, 0) |
| `tail` | `vec3` (optional) | End point in the bone's space (model units); equal to offset for a sphere. Defaults to vec3(0, 0, 0) |
| `radius` | `number` (optional) | Radius in model units (entity scale applies, bone scale does not). Defaults to 0.1 |

### SpringChainOptions

A spring bone chain: every skeleton node below `root` swings while `root` itself stays as animated.

| Field | Type | |
| --- | --- | --- |
| `root` | `string` (optional) | Root bone name of the chain (its descendants are simulated) |
| `stiffness` | `number` (optional) | How strongly each bone returns to its animated direction (0: rope). Defaults to 1 |
| `drag` | `number` (optional) | Velocity damping per step (0..1; 1: no swing). Defaults to 0.4 |
| `gravity` | `vec3` (optional) | World gravity vector in world units/s^2. Defaults to vec3(0, -1, 0) |
| `radius` | `number` (optional) | Bone thickness against colliders in model units. Defaults to 0.02 |
| `enabled` | `boolean` (optional) | Whether the chain is simulated. Defaults to true |

### SpringBonesOptions

Options for Entity:setSpringBones (and `springBones` in engine.create): secondary motion for capes, hair, ropes, tails and banners (docs/characters.md of the engine, "Spring bones").

| Field | Type | |
| --- | --- | --- |
| `chains` | `SpringChainOptions[]` (optional) | Chains of bones to simulate |
| `colliders` | `SpringColliderOptions[]` (optional) | Sphere or capsule colliders shared by every chain |
| `weight` | `number` (optional) | Blend of the simulated pose over the animated one (0..1). Defaults to 1 |

### `Entity:setSpringBones(settings)`

Adds or updates spring bones on an animated model (adding an Animator if needed so its rest pose is simulated).

| Argument | Type | |
| --- | --- | --- |
| `settings` | `SpringBonesOptions` |  |

### `Entity:removeSpringBones()`

Removes the entity's spring bones.

### `Entity:resetSpringBones()`

Snaps every spring bone chain back to the animated pose on the next update (no velocity, no swing).

### `Entity:bakeCubemap()`

Cubemap (the "Cubemap" component, made in the editor): captures what is around the entity and writes it to the probe's file under assets/probes/, setting its bakedPath, so saving the scene keeps it. Returns false when the entity is not a probe, the capture failed or the file could not be written. Does nothing while the editor is testing.

Returns `boolean`.

### `Entity:refreshCubemap()`

Cubemap: captures it again into memory only (nothing is written, the baked file stays as it is): for when something in the room changed. The result lasts until the scene is loaded again. Returns false if the entity is not a probe.

Returns `boolean`.

### `Entity:isCubemapStale()`

Cubemap: whether what it holds (the baked file or a capture) is of another position, box size or resolution than the probe has now, so it needs baking or refreshing.

Returns `boolean`.

### `Entity:setParam(name, value)`

Sets a parameter of its animation state machine: a number for a float, a boolean for a bool. A name the machine's file does not declare is a warning.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `value` | `number\|boolean` |  |

### `Entity:param(name)`

A parameter's value (booleans are 0 or 1; 0 for an unknown name).

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `number`.

### `Entity:trigger(name)`

Raises a trigger parameter: the next transition that waits for it may fire, and uses it up.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

### `Entity:playAudio()`

Starts its AudioSource (the sound attached to the entity, added in the editor; it follows the entity as it moves) over from the start, or continues it after pauseAudio. Does nothing without an AudioSource.

### `Entity:stopAudio()`

Stops its AudioSource and rewinds it.

### `Entity:pauseAudio()`

Holds its AudioSource where it is; playAudio continues from there.

### `Entity:sound(path, volume, pitch)`

Plays a sound from the entity's position.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ ("sounds/laser.wav") |
| `volume` | `number` (optional) | Defaults to 1 |
| `pitch` | `number` (optional) | Defaults to 1 (the sound as recorded) |

Returns `integer` handle For sound.stop, sound.setVolume and sound.isPlaying (0: nothing played).
