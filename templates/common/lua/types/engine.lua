---@meta
-- The Lua API Keep gives scripts (autocomplete and type hints for the Lua extension, sumneko.lua).
-- Written from the bindings in src/scripting/lua; tools/check_lua_api.py fails when a binding is missing here.

-- Script callbacks ---------------------------------------------------------------------------------------------------
-- A script is a .lua file: an entity's (its Script component) or the game script (project.json). Define these as
-- global functions; every one is optional. An error in a callback is shown on screen and stops that script until the
-- file is saved again.

---Entity script: once before its first onUpdate.
---@alias OnStart fun(self: Entity)

---Entity script: every frame, with the seconds since the last one.
---@alias OnUpdate fun(self: Entity, dt: number)

---Entity script: when a physics body of this entity touches another one. `point` and `normal` are the contact's (the normal
---is flipped for the other entity's call). Called on both entities' scripts.
---@alias OnContact fun(self: Entity, other: Entity, point: vec3, normal: vec3)

---Entity script: when a physics body of this entity stops touching another one (called on both entities' scripts, once
---per pair of bodies when the last part of their shapes lets go, like onContact's start). Not called when either entity is
---destroyed (or its body rebuilt by changing its RigidBody or scale) while they touch. Character controllers count, as for
---onContact.
---@alias OnContactEnd fun(self: Entity, other: Entity)

---Entity script: every frame two collision shapes overlap (called on both entities' scripts).
---@alias OnOverlap fun(self: Entity, other: Entity)

---Entity script: its animation state machine (see Entity:setAnimator) moved from the state `old` to `new`, in the layer
---`layer` ("base" for the top-level states, else the name of one of the file's layers). Not called for the default
---state it starts in.
---@alias OnStateChanged fun(self: Entity, old: string, new: string, layer: string)

---Entity script: after its file was saved and loaded again while the game runs (only if the script had started).
---@alias OnReload fun(self: Entity)

---The game script (assets/scripts/game.lua) has no `self`: `function onStart()`, `function onUpdate(dt)`, and its
---onReload gets nil.
---@alias GameOnUpdate fun(dt: number)

---The numbers, booleans, strings and vec3s the Properties panel lets you edit per entity. The values here are the
---defaults; the entity's own values are `self.<name>`. Other kinds of value are ignored.
---@type table<string, number|boolean|string|vec3>
properties = {}

---@type fun(self: Entity)
onStart = nil
---@type fun(self: Entity, dt: number)
onUpdate = nil
---@type fun(self: Entity, other: Entity, point: vec3, normal: vec3)
onContact = nil
---@type fun(self: Entity, other: Entity)
onContactEnd = nil
---The entity's joint broke (past its breakForce or breakTorque): what it held then, in N and N*m
---@type fun(self: Entity, force: number, torque: number)
onJointBroken = nil
---@type fun(self: Entity, other: Entity)
onOverlap = nil
---@type fun(self: Entity)
onReload = nil
---@type fun(self: Entity, old: string, new: string, layer: string)
onStateChanged = nil
---An animation event of the entity's state machine (see docs/animation.md of the engine, "Animation events"): `phase` is "fire" for a moment
---of a clip, "begin" and "end" for a window of it; `layer` is "base" for the top-level states. Only the script of the
---entity that has the machine hears it, like onStateChanged.
---@type fun(self: Entity, name: string, phase: string, layer: string)
onAnimationEvent = nil
---The entity, a NavAgent, came to a NavLink and leaves the ground (`phase` "start"), or is over it ("end"): play the
---animation here. `link` is the link's entity, nil if it is gone. Over a `manual` link the script sets self.position
---from "start" on (neither gravity nor `move` moves it), and calls self:finishNavLink() when it is there. One that is
---no agent hears the same as it gets on and off a ladder (self:climb).
---@type fun(self: Entity, link: Entity?, phase: "start"|"end")
onNavLink = nil
---The pair the entity was in (`self:pair`) is over: the animation of either ended, or with `broken` it was cut short
---(stopPair, or one of them was destroyed, went limp or was taken elsewhere). `other` is nil if it is gone.
---@type fun(self: Entity, other: Entity?, broken: boolean)
onPairEnded = nil

---The functions that the Action and Condition nodes of the entity's behavior tree call, by name (see docs/ai.md of the engine): `function
---behavior.swing(self, with)`, where `with` is the node's text. An action runs as a coroutine, so it may wait(); it worked
---unless it returns false. A condition answers at once, true or false.
---@type table<string, fun(self: Entity, with: string): boolean?>
behavior = {}
---An action of the entity's behavior tree was interrupted before it ended: undo here what it left half done.
---@type fun(self: Entity, name: string)
onActionStopped = nil

---Game script only: a menu (ui.menu, the pause menu too, named "pause") opened.
---@type fun(menu: string)
onMenuOpened = nil
---Game script only: a menu closed.
---@type fun(menu: string)
onMenuClosed = nil
---Game script only: a button of a menu's document asked for `action('name')`. `menu` is the menu's name.
---@type fun(menu: string, name: string)
onMenuAction = nil

---Game script only: a streamed area (see `streaming`) finished loading, its entities are there. `scene` is the file as the
---world file spells it. Also called for an area that was already open when streaming started.
---@type fun(scene: string)
onAreaLoaded = nil
---Game script only: a streamed area is gone (its entities destroyed).
---@type fun(scene: string)
onAreaUnloaded = nil
---A teleport is over (Entity:teleport): the areas there are loaded and the game runs again. The entity's own script gets
---it as onTeleported(self), the game script as onTeleported(entity).
---@type fun(entity: Entity)
onTeleported = nil
---The camera's lock-on target changed (camera.lockOn, unlock, a switch, or the lock letting go by itself); target is nil
---when it let go. The followed entity's own script gets it as onLockChanged(self, target), the game script as
---onLockChanged(target).
---@type fun(target: Entity|nil)
onLockChanged = nil
---Game script (and --script) only: a scene replaced the ones that were open (engine.loadScene, the editor's File > Open),
---its entities are there. `path` as it was asked for. Not called for additive scenes or streamed areas. A game whose
---scene that is not can put its menus, HUD (ui.unload) and music away.
---@type fun(path: string)
onSceneLoaded = nil

-- vec3 ---------------------------------------------------------------------------------------------------------------

---A 3D vector (positions, rotations in degrees, colors 0-1, velocities).
---@class vec3
---@field x number
---@field y number
---@field z number
---@operator add(vec3): vec3
---@operator sub(vec3): vec3
---@operator mul(vec3): vec3
---@operator mul(number): vec3
---@operator div(number): vec3
---@operator unm: vec3
---@overload fun(): vec3
---@overload fun(v: number): vec3
---@overload fun(x: number, y: number, z: number): vec3
vec3 = {}

---Its length.
---@param self vec3
---@return number
function vec3.length(self) end

---The same direction with length 1 (the vector itself when its length is 0).
---@param self vec3
---@return vec3
function vec3.normalized(self) end

---The dot product.
---@param a vec3
---@param b vec3
---@return number
function vec3.dot(a, b) end

---The cross product.
---@param a vec3
---@param b vec3
---@return vec3
function vec3.cross(a, b) end

---The distance between two points.
---@param a vec3
---@param b vec3
---@return number
function vec3.distance(a, b) end

---The point between a (t = 0) and b (t = 1).
---@param a vec3
---@param b vec3
---@param t number
---@return vec3
function vec3.lerp(a, b, t) end

-- Components ---------------------------------------------------------------------------------------------------------

---An entity's position, rotation (degrees) and scale.
---@class Transform
---@field position vec3
---@field rotation vec3
---@field scale vec3

---A light component. It is placed and aimed by its entity: a spot light on a child entity (a headlight, a torch) turns
---with its parent.
---@class Light
---@field color vec3
---@field intensity number
---@field range number How far a point or spot light reaches, in world units: it falls off like the inverse square of the distance and is exactly 0 at the range
---@field mode "realtime"|"mixed"|"baked" What engine.bakeLighting does with it: "mixed" bakes the light it bounces off static models (its direct light stays real time), "baked" all of it (the scene needs a Lightmap)
---@field flicker "none"|"torch"|"pulse"|"faulty"|"script" How its brightness changes by itself; "script": the game changes it, through `dimmer`. What a mixed or baked light bounced follows, when it was baked with any of these but "none"
---@field flickerSpeed number 1 is the normal speed
---@field flickerAmount number How much of the light the flicker takes away at most, from 0 to 1
---@field dimmer number Times the intensity: 0 is off, 1 (the default) as it is. Change this one, not `intensity`, to put out a light whose bounce is baked

---The particle emitter of an entity (`entity.particles`). Colors are an rgb vec3 with the alpha apart, so setting
---`startColor` keeps the alpha. Whatever you change applies to the particles emitted from then on.
---@class ParticleEmitter
---@field active boolean Whether it emits continuously (false: it only emits when you call Entity:burst; live particles keep flying)
---@field emitRate number Particles per second while active
---@field lifetime number Seconds a particle lives (varies by up to 20%)
---@field speed number Initial speed
---@field speedVariance number
---@field size number Initial size
---@field sizeDecay number Size at the end of life, as a fraction of the size at the start
---@field gravity vec3
---@field startColor vec3 Color at birth (rgb)
---@field startAlpha number
---@field endColor vec3 Color at the end of life (rgb)
---@field endAlpha number
---@field direction vec3 The way a cone or box emitter points
---@field offset vec3 From the entity's position
---@field spread number How far the cone opens (0: a line)
---@field maxParticles integer The most alive at once; emitting and Entity:burst stop there
---@field additive boolean Additive blending (glowing) instead of alpha
---@field friction number
---@field shape string "cone", "sphere", "box" or "ring"
---@field radius number Of the "sphere" shape
---@field surfaceOnly boolean "sphere": spawn on its surface instead of inside
---@field innerRadius number "ring"
---@field outerRadius number "ring"
---@field thickness number "ring": half its height
---@field halfExtents vec3 "box"
---@field count integer (read-only) particles alive now
local ParticleEmitter = {}

---A ribbon left behind by an edge that moves: a sword's swing, a projectile, a dash.
---@class Trail
---@field active boolean Whether it leaves a ribbon (false: what there is fades)
---@field start vec3 One end of the edge, in the entity's own space
---@field tip vec3 The other end, where the ribbon is strongest
---@field lifetime number Seconds until a piece of it is gone. Defaults to 0.2
---@field startColor vec3 Color at the edge (rgb)
---@field startAlpha number
---@field endColor vec3 Color where it ends (rgb)
---@field endAlpha number
---@field additive boolean Additive blending (glowing, the default) instead of alpha
---@field count integer (read-only) points it has now
local Trail = {}

-- Entity (`self`, `other`, and what engine.find and friends return) --------------------------------------------------

---An entity. Any other key is the entity's own Lua field (`self.speed = 5`, `other.health`), kept when the script
---reloads; the script's `properties` are set there too.
---@class Entity
---@field [string] any
---@field id integer (read-only)
---@field valid boolean (read-only) false once the entity was destroyed
---@field runtime boolean (read-only) true for entities the game created while it ran (create, spawn): they are not saved with the scene in the editor, and Stop discards them
---@field name string
---@field saveId string (read-only) its id in its scene file, what save slots know it by ("" for entities the game created while it ran: save games do not track those)
---@field respawns boolean Whether save.respawn() (a bonfire rest) brings it back after the game destroyed it, its state forgotten. Without it a destroyed scene entity stays gone in that save slot. Saved in the scene; the Properties panel has it too
---@field transform Transform|nil (read-only) a handle that looks the component up at each use: it is an error once the entity or its Transform is gone
---@field position vec3 Without a Transform, setting it does nothing
---@field rotation vec3 In degrees
---@field scale vec3 Size factor per axis
---@field forward vec3 (read-only) -Z turned by the entity's yaw (rotation.y), on the ground (y is 0)
---@field right vec3 (read-only) The way to its right, on the ground
---@field light Light|nil (read-only) a handle like `transform`: an error once the entity or its Light is gone
---@field trail Trail|nil (read-only) its trail (see Entity:addTrail), a handle like `transform`
---@field particles ParticleEmitter|nil (read-only) its particle emitter (see Entity:addParticles), a handle like `transform`: an error once the entity or its emitter is gone ("the entity's ParticleEmitter is gone")
---@field script Entity|nil (read-only) the entity itself when it has a Script component, else nil
---@field visible boolean (read-only) false after setVisible(false)
---@field velocity vec3 Linear velocity of its physics body
---@field angularVelocity vec3 Spin of its physics body, in degrees per second around each axis; also works on a body created this frame
---@field onGround boolean (read-only) whether its character controller stands on the ground
---@field animationState string (read-only) the state its animation state machine is in, "" without one (see Entity:animationLayerState for the layers)
---@field layer string Its collision layer (see physics.addLayer), for its body, character and collision box; "default" without any. Takes effect at once, also on a body that is already simulating; a name that is no layer is a warning and changes nothing
---@field audioPlaying boolean (read-only) its AudioSource is playing (not paused; false once a sound that does not loop ended)
---@field audioVolume number Its AudioSource's volume, 1 is normal (0 without an AudioSource)
---@field audioPitch number Its AudioSource's pitch, 1 is as recorded
---@field audioLoop boolean Whether its AudioSource starts over when it ends
---@field audioOcclusion boolean Whether walls muffle its spatial AudioSource (true by default)
local Entity = {}

---Destroys the entity. While the game runs with a save slot in use (save.useSlot), destroying an entity of a scene
---file is recorded in the slot: the scene comes without it from then on (until save.respawn() for entities that
---respawn).
function Entity:destroy() end

---Keeps a value for this entity in the save slot in use (a door opened, a lever pulled), there the next time its scene
---loads: read it back with savedState in the entity's start. nil forgets the key. Only for entities of a scene file,
---with a slot in use (false, with a warning, otherwise).
---@param key string
---@param value number|string|boolean|table|nil
---@return boolean
function Entity:setSavedState(key, value) end

---A value setSavedState kept for this entity in the save slot in use, or `fallback`.
---@param key string
---@param fallback? any
---@return any
function Entity:savedState(key, fallback) end

---Gives it a tag (a label like "enemy" to find groups of entities by: engine.findTagged). An entity has each tag once.
---Tags are saved in the scene and prefab files, and edited in the Properties panel.
---@param tag string
function Entity:addTag(tag) end

---Takes a tag away.
---@param tag string
function Entity:removeTag(tag) end

---Whether it has the tag.
---@param tag string
---@return boolean
function Entity:hasTag(tag) end

---Its tags.
---@return string[]
function Entity:tags() end

---Adds a particle emitter with the defaults (the one it has, unchanged) and returns it.
---@return ParticleEmitter
function Entity:addParticles() end

---Takes its particle emitter off, particles and all.
function Entity:removeParticles() end

---Emits `count` particles at once, from where the entity is, whether its emitter is active or not (an emitter with
---`active = false` only bursts: explosions, sparks). Stops at `maxParticles`. Does nothing without an emitter.
---@param count integer
function Entity:burst(count) end

---Removes every live particle (an active emitter goes on emitting).
function Entity:clearParticles() end

---Adds a trail, a ribbon behind an edge that moves (the one it has, unchanged), and returns it. With a hitbox its edge is
---the hitbox's: the blade.
---@return Trail
function Entity:addTrail() end

---Takes its trail off, ribbon and all.
function Entity:removeTrail() end

---Whether it has an engine component: "Model", "RigidBody", "CharacterController", "Light", "Camera", "Animator",
---"Script", "Transform", "AudioSource", "ReverbZone", "Skybox", "Cubemap", "LightProbeVolume", "Lightmap", "Decal", "Collision", "ParticleEmitter", "Trail", "Hitbox", "Hurtboxes", "Ragdoll", "SpringBones", "Behavior", "Parent" or "Hidden", or a game component
---registered in C++ (by the name it was registered with).
---@param component string
---@return boolean
function Entity:has(component) end

---Its parent, or nil.
---@return Entity|nil
function Entity:parent() end

---Makes `parent` its parent (nil for none); false when the engine refuses.
---@param parent Entity|nil
---@return boolean
function Entity:setParent(parent) end

---Its children.
---@return Entity[]
function Entity:children() end

---Options for Entity:attachTo. Everything is optional.
---@class AttachOptions
---@field offset? vec3 Position relative to the bone. Defaults to vec3(0)
---@field rotation? vec3 Euler angles in degrees relative to the bone. Defaults to vec3(0)
---@field scale? vec3 Scale relative to the bone (its own scale when left out)
---@field keepWorld? boolean Keep its current place in the world instead of snapping to the bone. Defaults to false

---Where `engine.create{ socket = ... }` puts the new entity: on a bone of `target`'s skeleton.
---@class SocketOptions
---@field target Entity The animated entity (or one above it): the bone is looked up in its skeleton, or in the first animated model below it
---@field bone string Name of the bone, as Entity:bones lists them
---@field offset? vec3 Position relative to the bone (the same as `position` in the description)
---@field rotation? vec3 Euler angles in degrees relative to the bone
---@field scale? vec3 Scale relative to the bone

---Makes it follow a bone of `target`'s skeleton (or of the first animated model below `target`), snapping to the bone
---(plus `offset` and `rotation`) unless `keepWorld` is true: a sword on `"hand.r"`, a shield on `"hand.l"`, a helmet on
---`"head"`. Pass `nil` (or call Entity:detach) to let go, keeping its current place in the world.
---@param target Entity|nil
---@param bone? string
---@param options? AttachOptions
---@return boolean
function Entity:attachTo(target, bone, options) end

---Lets go of its parent or bone, keeping its current place in the world.
function Entity:detach() end

---The name of the bone it is attached to ("" when not attached to a bone).
---@return string
function Entity:attachedBone() end

---The names of the bones in its skeleton (or in the first animated model below it); empty without one.
---@return string[]
function Entity:bones() end

---Paints its model one solid color (0-1 per channel).
---@param color vec3
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setColor(color, part) end

---The color of its model's first part (white without a model).
---@return vec3
function Entity:color() end

---Runs a function as a coroutine that can `wait`, and ends it when the entity is destroyed:
---`self:run(function() wait(1) self:setColor(vec3(1, 0, 0)) wait(0.5) self:destroy() end)`.
---It starts at once, up to its first wait. Waits follow game time (time scale and pause). An error inside is reported
---on screen like any script error, and ends the coroutine.
---@param fn fun()
---@return integer handle For engine.stop
function Entity:run(fn) end

---Makes its model glow with a color.
---@param color vec3
---@param strength? number Defaults to 1
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setEmission(color, strength, part) end

---Shows or hides it (and its model's shadow), or a single part of its model.
---@param visible boolean
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the whole entity without it
function Entity:setVisible(visible, part) end

---Whether the entity (or a part of its model) is visible.
---@param part? integer|string A submesh number (from 0) or part name; the whole entity without it
---@return boolean
function Entity:isVisible(part) end

---Puts an image on its model (a part of the material).
---@param slot "diffuse"|"normal"|"emission"|"metallicRoughness"|"occlusion"|"height" "metallicRoughness" is a glTF-style map (G = roughness, B = metallic; they multiply setRoughness / setMetallic); "occlusion" reads R (an ORM map can be both); "height" reads R (white high, black setHeightScale below) and gives the surface depth with the standard shader
---@param path string Relative to assets/ ("textures/brick.png")
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setTexture(slot, path, part) end

---How metallic its model is, from 0 (a dielectric, the default) to 1 (a metal, which tints its reflections with the base color).
---@param metallic number 0 to 1
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setMetallic(metallic, part) end

---How rough its model's surface is, from 0 (a mirror) to 1 (completely matte). Defaults to 0.5.
---@param roughness number 0 to 1
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setRoughness(roughness, part) end

---Shows its model (or only the part) at its color alone, with no lights, shadows or reflections: a black one is a void.
---@param unlit boolean
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setUnlit(unlit, part) end

---Enables or disables screen-space reflections on a transparent part (true by default).
---@param enabled boolean
---@param part? integer|string Submesh index or part name; omit for every part
function Entity:setScreenReflections(enabled, part) end

---Sets the refraction strength (0 to 1, default 0) on a transparent part; bends what is behind it using the opaque
---color and depth copy.
---@param refraction number
---@param part? integer|string Submesh index or part name; omit for every part
function Entity:setRefraction(refraction, part) end

---Sets how deep a "height" texture makes the surface look, in texture coordinates (0 to 0.2, default 0.02; 0 turns it
---off). Standard shader only: not on parts with a custom shader or an alpha cutout.
---@param scale number
---@param part? integer|string Submesh index or part name; omit for every part
function Entity:setHeightScale(scale, part) end

---Sizes its Collision box (made if it has none) to its model, as rotated and scaled now. Call it again after changing the
---rotation or scale a lot: the box itself does not rotate.
---@param fit? number Scales the box around its center: below 1 for forgiving hitboxes, above 1 for generous ones. Defaults to 1
---@param isStatic? boolean A box that never moves counts only against moving ones. Defaults to false
function Entity:fitCollision(fit, isStatic) end

---Whether its Collision box overlaps the other's now (the boxes `collision = true` in engine.create makes, or
---fitCollision). Positions are as they are when called, so move, then ask. For physics bodies there is onContact.
---@param other Entity|nil
---@return boolean
function Entity:isTouching(other) end

---Options for Entity:setHitbox (and `hitbox` in engine.create). Omitted endpoints are fitted along the entity's Model.
---@class HitboxOptions
---@field start? vec3 Base of the blade capsule, in the entity's own space
---@field tip? vec3 Tip of the blade capsule, in the entity's own space
---@field radius? number Radius of the capsule, in the entity's own space (scales with the entity)
---@field characters? boolean Hit CharacterControllers (enemies, the player) as well as physics bodies. Defaults to true
---@field layers? string[] Only bodies on these collision layers count; every layer without it
---@field ignore? Entity Extra entity (and its children) to skip; the weapon's own parent hierarchy is always skipped

---Gives it a swept capsule hitbox along its blade (fitted to its Model when `start`, `tip` or `radius` are left out).
---@param options? HitboxOptions
function Entity:setHitbox(options) end

---Removes its hitbox.
function Entity:removeHitbox() end

---Whether it has a hitbox.
---@return boolean
function Entity:hasHitbox() end

---Sizes its hitbox capsule along the longest axis of its Model.
function Entity:fitHitbox() end

---Sweeps its hitbox from the blade's previous pose to its current one (translation and rotation alike) while `active`
---is true, returning each target struck for the first time in this swing (`RaycastHit`: `entity`, `point`, `normal`,
---`distance`). Passing `false` ends the swing so the next window can hit them again. One that has hurtboxes
---(Entity:setHurtboxes) is hit on the capsules of its bones instead of its character capsule, and the hit has the
---`bone` (damage by body part: "head", a hand...).
---@param active? boolean Defaults to true
---@return RaycastHit[]
function Entity:sweep(active) end

---Clears the current swing's hit list and previous blade pose so the next sweep starts fresh.
function Entity:resetHitbox() end

---Gives a part the shared material of a material file (assets/materials/*.mat.json: a shader with its values, the
---color, the textures and the PBR values). Every part using the file shows a change to it; changing this part
---afterwards (setColor, setShader...) gives this entity its own copy. A file that cannot be read is a warning.
---@param path? string Relative to assets/ ("materials/brick.mat.json"); nil or "" gives back the model file's own material
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
---@return boolean set Whether the material was set
function Entity:setMaterial(path, part) end

---The material file a part uses or was copied from ("" for the model file's own material).
---@param part? integer|string A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default
---@return string
function Entity:material(part) end

---Draws a part (or all of them) of its model with a custom surface shader: a .glsl file with a
---`void surface(inout Surface s)` and/or `void vertex(inout VertexData v)` function that the engine adds to its lit
---shader, so lights, shadows and fog still apply (see docs/materials.md of the engine, "Custom surface shaders"; examples in
---shaders/examples/). Only this entity changes, not others made from the same model. A file that does not compile is
---logged with its name and the model keeps the standard shader.
---@param path? string Relative to assets/ ("shaders/examples/water.glsl"); nil or "" is back to the standard shader
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setShader(path, part) end

---The shader file a part uses ("" for the standard shader).
---@param part? integer|string A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default
---@return string
function Entity:shader(part) end

---Gives one of its custom shader's parameters a value (set the shader first). A name the shader does not declare, or a
---value of the wrong kind, is a warning.
---@param name string The name in the .glsl file's `struct Params`
---@param value number|vec3|number[]|string A number for a float; a vec3 or a table of 2, 3 or 4 numbers for a vecN; a
--- texture path relative to assets/ for a Texture
---@param part? integer|string Only this part of the model: a submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; every part without it
function Entity:setShaderParam(name, value, part) end

---A custom shader parameter's value on a part: what was set, or the file's default. Floats come back as numbers, vec3 as a
---vec3, vec2 and vec4 as tables of numbers, textures as their path; nil for a name the shader does not have.
---@param name string
---@param part? integer|string A submesh number (from 0, as the editor lists them) or the name of an OBJ object/group or glTF node; the first part by default
---@return number|vec3|number[]|string|nil
function Entity:shaderParam(name, part) end

---Adds an impulse to its physics body.
---@param impulse vec3
function Entity:impulse(impulse) end

---Adds a force to its physics body for this frame (N): call it every frame to keep pushing, with no need of dt.
---@param force vec3
function Entity:force(force) end

---Adds a torque to its physics body for this frame only (N*m, about each axis): call it every frame to keep spinning it up.
---@param torque vec3
function Entity:torque(torque) end

---Adds an angular impulse to its physics body now (N*m*s): an immediate spin.
---@param impulse vec3
function Entity:angularImpulse(impulse) end

---Adds an impulse at a world point instead of the center of mass (N*s): the body moves and spins, as an off-center hit does.
---@param impulse vec3
---@param point vec3
function Entity:impulseAt(impulse, point) end

---Adds a force at a world point instead of the center of mass, for this frame (N): the body moves and spins.
---@param force vec3
---@param point vec3
function Entity:forceAt(force, point) end

---Joins its physics body to another entity's body or to the world with a joint (a Jolt constraint), replacing the one it has.
---Put it on the dynamic body that should move: a wall on a hinge, a door, a platform on a rail, a pendulum. Angles and positions
---(limits, motor, jointAngle) are measured from the pose the joint was built in. See JointOptions.
---@param options JointOptions
function Entity:setJoint(options) end

---Takes its joint off; the body moves freely again.
function Entity:removeJoint() end

---@class ReverbZoneOptions
---@field preset? "small"|"room"|"bathroom"|"hall"|"cave" Sets roomSize, damping, wet and width first; the other keys override it
---@field radius? number Meters around the entity's position (default 10)
---@field blendDistance? number The reverb fades in over this distance inside the edge (default 4)
---@field priority? integer Where zones overlap, the higher one is laid over the lower (default 0)
---@field roomSize? number 0..1, how long the tail lasts (default 0.6)
---@field damping? number 0..1, how fast the highs die out (default 0.5)
---@field wet? number 0..1, how loud the reverb is (default 0.3)
---@field width? number 0..1, stereo spread of the tail (default 1)

---Makes sound effects echo while the listener (the camera) is inside a sphere around this entity, replacing the zone it
---has. Without options, the default zone. Music is not reverberated.
---@param options? ReverbZoneOptions
function Entity:setReverbZone(options) end

---Takes its reverb zone off.
function Entity:removeReverbZone() end

---Whether it has a joint (built or still waiting for its target).
---@return boolean
function Entity:hasJoint() end

---Whether its joint broke (past its breakForce or breakTorque). setJoint builds it again, even with the same values; setJointMotorSpeed and setJointMotorTarget leave it broken.
---@return boolean
function Entity:isJointBroken() end

---The hinge's current angle in degrees from the pose it was built in (-180 to 180, turning right-handed about its axis); 0 without a built hinge.
---@return number
function Entity:jointAngle() end

---The slider's current position in units from the pose it was built in; 0 without a built slider.
---@return number
function Entity:jointPosition() end

---Makes its joint's motor keep this speed up (degrees per second for a hinge, units per second for a slider), limited by maxMotorForce. Warns without a joint.
---@param speed number
function Entity:setJointMotorSpeed(speed) end

---Makes its joint's motor go to this angle (degrees, hinge) or position (units, slider) and hold it, as a spring (see springFrequency). Warns without a joint.
---@param target number
function Entity:setJointMotorTarget(target) end

---Switches its joint's motor off: the hinge or slider moves freely (apart from limits).
function Entity:stopJointMotor() end

---Sends a NavAgent (a component of the scene, see docs/navigation.md of the engine, "Enemies and navigation agents") to the walkable ground nearest to
---the point, within a unit: it plans its way over the navigation map (nav.build) and walks it, around walls and the other
---agents, with its character controller when it has one. Call it again to change the target (every few tenths of a second
---is fine for a chase). False, and the agent stays as it was, when there is no map or no ground near the point, or the entity
---has no NavAgent (a warning).
---@param point vec3
---@return boolean
function Entity:moveTo(point) end

---Makes a NavAgent stop and forget where it was going; its agentState is "idle".
function Entity:stopMoving() end

---What a NavAgent is doing: "idle" (nowhere to go), "moving", "arrived" (within its stoppingDistance of the target) or
---"unreachable" (no way to the target: it goes to the nearest point it can reach, and stays "unreachable").
---@return "idle"|"moving"|"arrived"|"unreachable"
function Entity:agentState() end

---The velocity a NavAgent walks with, on the ground (y is 0): feed its length to an animation's `speed`.
---@return vec3
function Entity:agentVelocity() end

---Changes a NavAgent's maxSpeed, in units per second.
---@param speed number
function Entity:setAgentSpeed(speed) end

---Gives it the behavior tree that decides what it does (see docs/ai.md of the engine), "ai/guard.behavior.json", instead of the one it
---has; "" takes it off. What it was doing ends, and it keeps its memory.
---@param path string
function Entity:setBehavior(path) end

---The file of its behavior tree, or "".
---@return string
function Entity:behavior() end

---Stops its behavior tree (what it was doing ends at once), or lets it begin again, from the root.
---@param enabled boolean
function Entity:enableBehavior(enabled) end

---@return boolean
function Entity:behaviorEnabled() end

---What it remembers under that name: what the fields of its behavior tree read as "$name". Nil when there is nothing, or
---the entity it remembered is gone.
---@param name string
---@return boolean|number|string|vec3|Entity|nil
function Entity:memory(name) end

---Makes it remember something, for its behavior tree; nil forgets it. False, with a warning, when the entity has no
---behavior tree or the number is not finite.
---@param name string
---@param value boolean|number|string|vec3|Entity|nil
---@return boolean
function Entity:setMemory(name, value) end

---@class NavLinkOptions
---@field type? "jump"|"climb"|"walk" An arc, a ladder at half the agent's speed or a straight line at its speed (default "jump")
---@field to? vec3 The far end, in the entity's own space (default 3 units ahead). The near end is the entity's position
---@field bidirectional? boolean Off: only from the entity to `to` (default true)
---@field radius? number How far from each end the walkable ground may be (default 0.6)
---@field jumpHeight? number Of a jump: how far above the higher end the arc goes (default 0.5)
---@field ledge? number Of a climb: the last of the way, on the level over the edge at the top; the ladder leans when its ends are farther apart (default 1)
---@field duration? number Seconds the crossing takes; 0 (the default) works it out from the distance and the agent's speed
---@field manual? boolean The agent's script moves it across, see onNavLink (default false)
---@field enabled? boolean Off: no path goes over it (default true)

---Makes this entity a link of the navigation map, replacing the one it has: agents (and nav.path) go from it to `to`
---where the ground does not lead, a ledge, a gap or a ladder. The part of the map it is in is made again.
---@param options NavLinkOptions
function Entity:setNavLink(options) end

---Takes its link off.
function Entity:removeNavLink() end

---The link this NavAgent is crossing now (from onNavLink's "start" to its "end"), or the ladder it climbs, or nil.
---@return Entity?
function Entity:navLink() end

---Ends this NavAgent's crossing of a link where it is now: how a script says it is over a `manual` one. One that climbs
---a ladder lets go of it. False when it is on none.
---@return boolean
function Entity:finishNavLink() end

---For a character that is no NavAgent, the player's: gets on the ladder, an entity with a "climb" link (setNavLink), at the
---nearest place of it: at its foot, from the top or in the middle of a fall. Then setClimbSpeed takes it up and down, and
---it comes off by itself at either end. Meanwhile `move` does nothing, it does not fall and it faces the ladder; `jump`
---leaps off, finishNavLink lets go, and onNavLink tells of the start and the end. It needs no navigation map. False when
---it cannot now: too far, limp, in a pair, on a link, the ladder is off, or somebody is on that part of it.
---@param ladder Entity
---@param reach? number The farthest the ladder may be from its feet (default 1.5)
---@return boolean
function Entity:climb(ladder, reach) end

---How fast it climbs the ladder it is on: up, or down when negative, in units per second. It stays set; 0 as it gets on.
---@param speed number
function Entity:setClimbSpeed(speed) end

---@class Climbing
---@field height number How far up the ladder it is, along it
---@field length number How long the ladder is
---@field speed number How fast it goes up now, or down when negative; 0 when somebody is in its way
---@field over boolean It is getting on, or going over the edge at the top, which it does by itself

---Where it is on the ladder it climbs, for its animation; nil when it is on none. An agent on its way over a "climb"
---link has it too.
---@return Climbing?
function Entity:climbing() end

---Whether it sees the target: the target is within `range` of its eye, inside its field of view on the ground (centered on where
---it faces, see Entity.forward), and a physics raycast from its eye to the target's position hits nothing (walls, floors and
---crates block it; both entities' own bodies and sensors do not). Meant for scripts of enemies, once a few times a second.
---@param target Entity
---@param options? SightOptions
---@return boolean
function Entity:canSee(target, options) end

---The straight distance between the positions of the two entities.
---@param other Entity
---@return number
function Entity:distanceTo(other) end

---Options for Entity:canSee. Everything is optional.
---@class SightOptions
---@field range? number How far it sees. Defaults to 20
---@field angle? number The width of its field of view, in degrees, centered on where it faces. Defaults to 120
---@field eyeHeight? number How far above its position its eye is (a character's position is its middle). Defaults to 0.6

---Sets the velocity its character controller walks with.
---@param velocity vec3
function Entity:move(velocity) end

---Makes its character controller jump with this speed.
---@param speed number
function Entity:jump(speed) end

---Plays an animation clip. The second argument is the fade in seconds, or a table of options:
---`{ fade = 0.2, loop = true, rootMotion = true }`. `rootMotion` (true, or `{ scale = 1, rotation = false }`) makes the
---clip's root bone move the character instead of the mesh: see docs/animation.md of the engine, "Root motion".
---@param clip string
---@param fade? number|table Seconds to blend from the current clip (defaults to 0.2), or `{ fade, loop, rootMotion }`
---@param loop? boolean Defaults to true
function Entity:play(clip, fade, loop) end

---The names of its animation clips.
---@return string[]
function Entity:clips() end

---@class AddClipsOptions
---@field name? string Names the clip of a file that has only one
---@field bones? table<string, string|false> Which of this model's bones each of the file's is, where names do not say (false: none)

---Gives its model the animation clips of another glTF file (a pack of animations): one of the same rig, or of another
---humanoid. Every entity of the model has them from then on. A clip whose name the model already has is not added. Reads
---the file at once: call it while loading, or name it in `<model>.import.json` (`{ "animations": ["models/pack.glb"] }`).
---@param file string Relative to assets/
---@param options? AddClipsOptions
---@return boolean added False when the model is not animated, or the file has no clip for its bones
function Entity:addClips(file, options) end

---Gives it the animation state machine in a JSON file (relative to assets/, e.g. "animators/tentacle.json"; the format
---is in docs/animation.md of the engine) and starts it in its default state. States play clips, parameters and transitions between states
---cross-fade. A missing or invalid file is logged and the machine does nothing; "" removes the machine. Calling
---Entity:play on an entity with a machine takes over until the machine changes state.
---@param path string
function Entity:setAnimator(path) end

---The state one of its animation state machine's layers is in. "base" or "" is the top-level states, the same as
---`entity.animationState`; "" for a name the file has no layer of, and without a machine. Animation layers play their own
---states on top of the base, on the bones their mask lets through (see docs/animation.md of the engine, "Animation layers").
---@param layer string
---@return string
function Entity:animationLayerState(layer) end

---Whether a window of its animation state machine's events with that name is open, in any layer: true from the "begin"
---event until the "end" one (the onAnimationEvent for a "begin" sees true, the one for an "end" sees false). False
---without a machine. For a script that is not the machine's to poll, e.g. a parent of the model.
---@param name string
---@return boolean
function Entity:inAnimationWindow(name) end

---Whether root motion moves it: it is the model whose animation state (or play) has root motion, or the character that
---one moves (the nearest CharacterController up its parents). While it does, what a script or a NavAgent sets with
---`move` is replaced by the animation's.
---@return boolean
function Entity:rootMotionActive() end

---What root motion moved it by in the last physics step, in world space (zero when it is not active).
---@return vec3
function Entity:rootMotionDelta() end

---@class LookAtOptions
---@field weight? number 0 to 1: how much of the turn it takes (1)
---@field maxAngle? number degrees the bones may turn in all, away from where the animation has them (70)
---@field speed? number how fast it follows, 1/s: the turn eases in, and out when it is let go (8)
---@field bones? string[] the bones that turn, root first, sharing the turn (the chest and the head)
---@field offset? vec3 added to the target, to aim at an entity's head and not its middle

---Turns the bones of the entity's skeleton (its model, or the first one below it) toward `target` after the animation: a
---world point, or an entity (followed as it moves). `nil` lets go, easing out. A skeleton without the bones ignores it.
---@param target vec3|Entity|nil
---@param options? LookAtOptions
function Entity:lookAt(target, options) end

---Whether it is turning toward something (not while easing out after `lookAt(nil)`).
---@return boolean
function Entity:isLookingAt() end

---@class RagdollOptions
---@field impulse? vec3 a push when going limp (the killing blow), in kg * units/s
---@field at? vec3 where in the world the push lands (the middle of the chest)
---@field blendBack? number turning off: seconds to blend from the ragdoll's pose to the animation's (0: at once). Not given: the entity's RagdollSettings.blendBack, or 0 without settings

---Makes the character go limp and fall by physics (`true`), or gets it up again (`false`): the pose blends back to the
---animation over `blendBack` seconds, with the character standing where the hips ended. The entity is the character (with
---the CharacterController), its animated model, or a parent of them. Returns false when there is no animated model
---to do it to. Nothing of it is saved.
---@param on boolean
---@param options? RagdollOptions
---@return boolean
function Entity:ragdoll(on, options) end

---Whether the ragdoll's bodies are there (not while the pose is blending back).
---@return boolean
function Entity:isRagdoll() end

---@class PairOptions
---@field state? string the state of its animation state machine that it plays, from the start
---@field clip? string or else a clip of its model. Neither: it goes on with what it plays
---@field targetState? string the same for the target
---@field targetClip? string
---@field offset? vec3 where the target is, as seen by this entity: -z is ahead, and y how much higher its feet are: other than 0, the one that goes to its place is held up in the air (vec3(0, 0, -1))
---@field bone? string a bone of the one who stays that the other is held by: its middle goes wherever the bone does, up in the air too. `offset` is then from the bone, in its axes and scale (vec3(0))
---@field turn? number degrees the target is turned from the way this entity faces: 180 face to face, 0 its back to it (180)
---@field bringTarget? boolean the target goes to its place, instead of this entity (false)
---@field blend? number seconds it takes to get there (0.15)
---@field fade? number seconds the animations take to come in (0.1)
---@field hold? boolean false: once in place each goes where its own root motion takes it (true)

---Two characters in one animation: a backstab, a riposte, a grab. Both begin their side of it, this one goes to its
---place beside `target`, and they stay so until either's state or clip is over: nothing else moves or turns them
---meanwhile, and they do not push each other. Their scripts get onPairEnded(self, other, broken). False when they
---cannot now: one is gone, limp, on a NavLink or in another pair; or, with a warning, when a state or a clip is not
---there. How near they must be, and who may do it to whom, is the game's to check first.
---@param target Entity
---@param options? PairOptions
---@return boolean
function Entity:pair(target, options) end

---Lets both go before their animations are over; what they play goes on.
function Entity:stopPair() end

---The other one of the pair it is in, or nil.
---@return Entity?
function Entity:pairedWith() end

---@class TeleportOptions
---@field rotation? vec3 its rotation there, in degrees (not given: it keeps its own)
---@field wait? boolean false: only move, even while a world streams (default true)

---Sends the entity somewhere else in the world (a bonfire warp, a door, a respawn): its position (and rotation), with no
---speed left from a fall or a run. While a world streams (see `streaming`), the game then holds until the areas around
---the destination are loaded, whatever the streaming focus is: the game clock stops (scripts get a delta of 0, nothing
---falls), the loading screen (ui.loadingScreen) shows when it takes longer than its delay, and onTeleported is called
---when it is over (engine.isTeleporting is true until then). Without streaming it only moves, and onTeleported is called
---at once. A teleport while another waits replaces it. A place in another scene that is not an area of the world is
---engine.loadScene's job, with the entity placed in onSceneLoaded.
---@param position vec3
---@param options? TeleportOptions
---@return boolean ok false when the entity is gone
function Entity:teleport(position, options) end

---Options for Entity:setRagdollSettings (and `ragdoll` in engine.create): the character's ragdoll settings (docs/characters.md of the engine, "Ragdoll").
---@class RagdollSettings
---@field asset? string A ragdoll file under assets/ (e.g. "ragdolls/boss.json") instead of the model's own, so characters sharing a model can differ. Defaults to the model's own
---@field massScale? number Multiplies the mass of every body. Defaults to 1
---@field startLimp? boolean Goes limp as soon as the game runs (a corpse placed in the level). Defaults to false
---@field blendBack? number Seconds the get-up blend takes when ragdoll(false) is given no blendBack. Defaults to 0.5
---@field hurtboxes? boolean Where the switch was before Entity:setHurtboxes: true adds the hurtboxes as fitted (unless it has them), false removes them

---Adds or updates the character's ragdoll settings. The component sits on the character or its model; without it a character still goes limp from script, with the defaults.
---@param settings RagdollSettings
function Entity:setRagdollSettings(settings) end

---Removes the character's ragdoll settings.
function Entity:removeRagdollSettings() end

---What one bone's hurtbox has of its own. With `start` and `tip` it is a capsule set by hand in place of the one fitted to the mesh.
---@class HurtboxOptions
---@field enabled? boolean false: weapons pass through the bone. Defaults to true
---@field start? vec3 One end of the capsule, in the bone's own space, in the model's units (goes with `tip`)
---@field tip? vec3 Its other end
---@field radius? number Its radius (goes with `start` and `tip`). Defaults to 0.1

---Options for Entity:setHurtboxes (and `hurtboxes` in engine.create).
---@class HurtboxesOptions
---@field scale? number How thick all of them are, against their fit to the mesh. Defaults to 1
---@field bones? table<string, HurtboxOptions|boolean> By bone name; false turns the bone off. A bone not named is as fitted

---Weapons (Entity:sweep) hit a capsule on each bone of its animated model, fitted to the mesh and posed by the animation, instead of its character capsule or body, and the hit says which (`bone`): docs/characters.md of the engine, "Hurtboxes". Any skeleton will do, not only a humanoid's. Replaces the ones it had; without options they are as fitted.
---@param options? HurtboxesOptions
function Entity:setHurtboxes(options) end

---Removes its hurtboxes: weapons hit its character capsule or body again.
function Entity:removeHurtboxes() end

---Turns one bone's hurtbox off (behind a shield, a part that is gone) or on again. False without hurtboxes or without that bone.
---@param bone string
---@param enabled boolean
---@return boolean ok
function Entity:setHurtboxEnabled(bone, enabled) end

---Whether the bone has a hurtbox that weapons hit.
---@param bone string
---@return boolean
function Entity:isHurtboxEnabled(bone) end

---The names of the bones that have a hurtbox (ones that are off too), whether or not setHurtboxes was called; empty without an animated model.
---@return string[]
function Entity:hurtboxBones() end

---A sphere (tail == offset) or capsule (offset to tail) collider attached to a bone of the same skeleton, in that bone's space.
---@class SpringColliderOptions
---@field bone? string Skeleton bone name to attach the collider to
---@field offset? vec3 Start point in the bone's space (model units). Defaults to vec3(0, 0, 0)
---@field tail? vec3 End point in the bone's space (model units); equal to offset for a sphere. Defaults to vec3(0, 0, 0)
---@field radius? number Radius in model units (entity scale applies, bone scale does not). Defaults to 0.1

---A spring bone chain: every skeleton node below `root` swings while `root` itself stays as animated.
---@class SpringChainOptions
---@field root? string Root bone name of the chain (its descendants are simulated)
---@field stiffness? number How strongly each bone returns to its animated direction (0: rope). Defaults to 1
---@field drag? number Velocity damping per step (0..1; 1: no swing). Defaults to 0.4
---@field gravity? vec3 World gravity vector in world units/s^2. Defaults to vec3(0, -1, 0)
---@field radius? number Bone thickness against colliders in model units. Defaults to 0.02
---@field enabled? boolean Whether the chain is simulated. Defaults to true

---Options for Entity:setSpringBones (and `springBones` in engine.create): secondary motion for capes, hair, ropes, tails and banners (docs/characters.md of the engine, "Spring bones").
---@class SpringBonesOptions
---@field chains? SpringChainOptions[] Chains of bones to simulate
---@field colliders? SpringColliderOptions[] Sphere or capsule colliders shared by every chain
---@field weight? number Blend of the simulated pose over the animated one (0..1). Defaults to 1

---Adds or updates spring bones on an animated model (adding an Animator if needed so its rest pose is simulated).
---@param settings SpringBonesOptions
function Entity:setSpringBones(settings) end

---Removes the entity's spring bones.
function Entity:removeSpringBones() end

---Snaps every spring bone chain back to the animated pose on the next update (no velocity, no swing).
function Entity:resetSpringBones() end

---Cubemap (the "Cubemap" component, made in the editor): captures what is around the entity and writes it to
---the probe's file under assets/probes/, setting its bakedPath, so saving the scene keeps it. Returns false when the
---entity is not a probe, the capture failed or the file could not be written. Does nothing while the editor is testing.
---@return boolean
function Entity:bakeCubemap() end

---Cubemap: captures it again into memory only (nothing is written, the baked file stays as it is): for when
---something in the room changed. The result lasts until the scene is loaded again. Returns false if the entity is not a probe.
---@return boolean
function Entity:refreshCubemap() end

---Cubemap: whether what it holds (the baked file or a capture) is of another position, box size or resolution
---than the probe has now, so it needs baking or refreshing.
---@return boolean
function Entity:isCubemapStale() end

---Sets a parameter of its animation state machine: a number for a float, a boolean for a bool. A name the machine's
---file does not declare is a warning.
---@param name string
---@param value number|boolean
function Entity:setParam(name, value) end

---A parameter's value (booleans are 0 or 1; 0 for an unknown name).
---@param name string
---@return number
function Entity:param(name) end

---Raises a trigger parameter: the next transition that waits for it may fire, and uses it up.
---@param name string
function Entity:trigger(name) end

---Starts its AudioSource (the sound attached to the entity, added in the editor; it follows the entity as it moves)
---over from the start, or continues it after pauseAudio. Does nothing without an AudioSource.
function Entity:playAudio() end

---Stops its AudioSource and rewinds it.
function Entity:stopAudio() end

---Holds its AudioSource where it is; playAudio continues from there.
function Entity:pauseAudio() end

---Plays a sound from the entity's position.
---@param path string Relative to assets/ ("sounds/laser.wav")
---@param volume? number Defaults to 1
---@param pitch? number Defaults to 1 (the sound as recorded)
---@return integer handle For sound.stop, sound.setVolume and sound.isPlaying (0: nothing played)
function Entity:sound(path, volume, pitch) end

-- engine -------------------------------------------------------------------------------------------------------------

---Options for engine.create. Everything is optional.
---@class EngineCreateOptions
---@field model? string "box", "sphere", "cylinder" or a model path relative to assets/
---@field position? vec3
---@field rotation? vec3 Degrees
---@field scale? vec3
---@field color? vec3 Solid color
---@field emission? vec3 Glow color
---@field glow? number Emission strength. Defaults to 1.5
---@field body? "static"|"dynamic"|"kinematic" Gives it a physics body (any other string makes it dynamic)
---@field shape? "box"|"sphere"|"capsule"|"convexHull"|"mesh" The body's shape. Defaults to "box"
---@field mass? number
---@field collision? boolean Adds collision from its model
---@field hitbox? HitboxOptions|boolean Adds a swept weapon capsule hitbox (true fits it to the model)
---@field ragdoll? RagdollSettings|boolean Adds the ragdoll settings (true: the defaults)
---@field hurtboxes? HurtboxesOptions|boolean Lets weapons hit the bones of its animated model (true: as fitted to the mesh)
---@field springBones? SpringBonesOptions Adds spring bone chains and colliders to an animated model
---@field socket? SocketOptions Follows a bone of another entity's skeleton; `position`, `rotation` and `scale` are then relative to the bone
---@field script? string Script path relative to assets/ ("scripts/coin.lua")
---@field behavior? string Behavior tree that decides what it does, relative to assets/ ("ai/guard.behavior.json")
---@field tags? string[] Tags to give it, e.g. {"enemy"}
---@field layer? string Collision layer of its body, character and collision box: "default", "static", "player", "enemy", "projectile", "trigger", or one from physics.addLayer. Defaults to "default"
---@field character? CharacterOptions|boolean A walking character (true for the defaults); it is its own physics body, so it replaces `body`. Its position is the capsule's middle
---@field agent? AgentOptions|boolean A NavAgent (true for the defaults): it walks the navigation map where Entity.moveTo sends it, moving its `character` or, without one, its position (then at its feet)
---@field components? string[] Game components registered by C++ (Engine::registerComponent), by name, added with their default values: {"Player"}. A project with no C++ has none

---Options for Entity:setJoint. Everything is optional; a key left out keeps its default. Angles are degrees, relative to the pose the
---joint was built in; a body that stalls a motor (a pillar in the way) stops it instead of being passed through.
---@class JointOptions
---@field type? "hinge"|"fixed"|"distance"|"slider"|"configurable" hinge: turns about `axis` (a door, a wheel); slider: moves along `axis` (a drawer, an elevator); fixed: welded in the current pose; distance: keeps two points apart; configurable: each of the six degrees of freedom locked, limited or free (a ball joint by default). Defaults to "hinge"; another string is an error
---@field target? string The Name of the entity it is joined to, which needs a physics body too. Empty (the default): the world. Nothing is built, with one warning, until it exists
---@field anchor? vec3 The pivot (or the attach point of a distance joint) in the entity's own space, scaled by its scale. Defaults to its origin
---@field targetAnchor? vec3 Distance only: the other end, in the target's own space (a world point when there is no target)
---@field axis? vec3 The hinge axis or slider direction, in the entity's own space. Defaults to vec3(0, 1, 0)
---@field limits? boolean Hinge and slider: stop at `min` and `max`. Defaults to false
---@field min? number Limit: degrees for a hinge (-180 to 0), units for a slider (at most 0). Defaults to -90
---@field max? number Limit: degrees for a hinge (0 to 180), units for a slider (at least 0). Defaults to 90
---@field minDistance? number Distance: the closest the points get. Both distances 0 (the default): the distance they are at when built
---@field maxDistance? number Distance: the farthest they get (a rod: equal to minDistance; a rope: minDistance 0)
---@field motor? "off"|"velocity"|"position" Hinge and slider: off lets it move freely, velocity keeps `motorSpeed` up, position goes to `motorTarget` and holds it. Defaults to "off"; another string is an error
---@field motorSpeed? number Degrees per second (hinge) or units per second (slider) for the velocity motor
---@field motorTarget? number Degrees or units for the position motor
---@field maxMotorForce? number The most the motor pushes: N*m for a hinge, N for a slider. Finite (the default is 100000) so a blocked motor stalls instead of exploding; it also caps a position motor's spring, so a heavy body that must hold a pose wants more
---@field springFrequency? number Hz. A position motor's stiffness (a door that swings back shut: motor "position", motorTarget 0, a low value like 2); for a distance joint it softens the limits into a rope or bungee. 0 (the default): a stiff 10 Hz motor, hard distance limits
---@field springDamping? number 0 (keeps oscillating) to 1 (settles without overshoot). Defaults to 1
---@field collideConnected? boolean Whether the two joined bodies collide with each other. Defaults to false
---@field secondaryAxis? vec3 Configurable: the frame's Y direction in the entity's own space (made perpendicular to `axis`, which is X). Defaults to vec3(1, 0, 0)
---@field linear? string[] Configurable: "locked", "limited" or "free" for moving along X, Y and Z of the frame. Defaults to {"locked", "locked", "locked"}
---@field angular? string[] Configurable: "locked", "limited" or "free" for turning about X (twist), Y and Z (swing). Defaults to {"free", "free", "free"}
---@field linearMin? vec3 Configurable: the limits of a "limited" position axis, in units (at most 0). Defaults to vec3(-1, -1, -1)
---@field linearMax? vec3 Configurable: at least 0. Defaults to vec3(1, 1, 1)
---@field angularMin? vec3 Configurable: the limits of a "limited" rotation axis, in degrees (-180 to 0). Defaults to vec3(-45, -45, -45)
---@field angularMax? vec3 Configurable: 0 to 180. Defaults to vec3(45, 45, 45)
---@field breakForce? number Any joint: past this force (N) in one physics step it breaks and the script hears onJointBroken. 0 (the default): never
---@field breakTorque? number Any joint: the same for torque (N*m). 0 (the default): never

---Options for a NavAgent in engine.create. Everything is optional.
---@class AgentOptions
---@field radius? number Defaults to 0.35
---@field height? number Defaults to 1.8
---@field maxSpeed? number Units per second. Defaults to 3.5
---@field maxAcceleration? number Units per second, per second. Defaults to 10
---@field stoppingDistance? number How close to the target counts as arrived. Defaults to 0.4
---@field avoidance? "off"|"low"|"medium"|"high" How carefully it steers around other agents (more costs more). Defaults to "medium"
---@field separation? number How hard other agents next to it push it away, 0 for none. Defaults to 1
---@field faceMovement? boolean Turns toward where it goes. Defaults to true
---@field turnSpeed? number Degrees per second. Defaults to 360
---@field useLinks? boolean Goes over NavLinks (Entity.setNavLink). Defaults to true

---Options for a character in engine.create. Everything is optional.
---@class CharacterOptions
---@field radius? number Defaults to 0.35; times the larger of the entity's x and z scales
---@field height? number Total, round ends included. Defaults to 1.8; times the entity's y scale
---@field maxSlope? number Steepest slope it climbs, in degrees. Defaults to 50
---@field stepHeight? number Highest step it climbs. Defaults to 0.35

---Entities, scenes and the window.
---@class engine
engine = {}

---The entity with this name, or nil.
---@param name string
---@return Entity|nil
function engine.find(name) end

---Every entity with this name, by entity number.
---@param name string
---@return Entity[]
function engine.findAll(name) end

---Runs a function as a coroutine that can `wait`; it lasts across scene loads (use self:run for one that should end
---with an entity). It starts at once, up to its first wait. Waits are game time, so they follow time.scale and stand
---still while paused. An error inside is reported on screen like any script error, and ends the coroutine.
---```lua
---engine.run(function()
---  ui.text("message", "Get ready")
---  wait(2)
---  ui.text("message", "Go!")
---end)
---```
---@param fn fun()
---@return integer handle For engine.stop
function engine.run(fn) end

---Stops a coroutine started with engine.run or self:run (nothing for one that already ended).
---@param handle integer
function engine.stop(handle) end

---Suspends the coroutine it is called in for that many seconds of game time; wait() until the next frame. Only inside
---engine.run / self:run (anywhere in the functions they call): elsewhere it is an error.
---@param seconds? number
function wait(seconds) end

---Every entity with this tag (self:addTag("enemy"), or tags = {"enemy"} in engine.create), by entity number.
---@param tag string
---@return Entity[]
function engine.findTagged(tag) end

---Every entity with a component, by entity number ("Model", "Script", or a game component registered in C++).
---@param component string
---@return Entity[]
function engine.findWithComponent(component) end

---Puts a copy of a prefab in the scene (its root at `position`, turned `rotation`).
---@param prefab string Path relative to assets/
---@param position? vec3
---@param rotation? vec3 Degrees
---@return Entity|nil
function engine.spawn(prefab, position, rotation) end

---Creates an entity.
---@param name string
---@param options? EngineCreateOptions
---@return Entity|nil
function engine.create(name, options) end

---Destroys an entity (nothing for nil or one already destroyed).
---@param entity Entity|nil
function engine.destroy(entity) end

---Loads a scene file, replacing the current place (the active scene, its areas, and runtime entities).
---The Game layer (loaded with engine.loadGameLayer or project.json's "game") survives the switch.
---@param path string Relative to assets/
function engine.loadScene(path) end

---Loads the Game layer file (player, camera, HUD, managers) into the dedicated Game slot.
---Entities in the Game layer survive engine.loadScene and are reset on editor Stop like everything else.
---Passing "" unloads the Game layer. Returns false if the file could not be read.
---@param path string Relative to assets/
---@return boolean
function engine.loadGameLayer(path) end

---Unloads the Game layer and destroys its entities.
function engine.unloadGameLayer() end

---The loaded Game layer file path, or "" if none is loaded.
---@return string
function engine.gameLayerPath() end

---The active scene's file (the last one loaded with loadScene, until engine.setActiveScene picks another), "" before one was.
---@return string
function engine.activeScene() end

---Opens one more scene file next to the ones that are open, keeping their entities (several scenes at once, each entity
---in one of them). Like engine.loadScene it reads the models first (engine.isLoadingScene is true meanwhile) and makes
---the entities at the end of a frame; asking for a file that is already open does nothing. The active scene and the
---Adds a scene file as a `script` area of the active scene (owned per ScriptOwnership: when called from an entity's
---script, it unloads when that entity is destroyed). The active scene and active camera stay as they are (a camera the
---file marks active takes the view only if there was none), and the file's collision layers are added to the ones in
---effect. Only the active scene's Environment (Skybox and directional lights) counts; Skybox and directional lights in
---a non-active additive scene are ignored until it becomes the active scene. Entities of different scenes find each
---other by name (engine.find): a parent or a prefab link never crosses scenes, and parenting an entity under one of
---another scene moves it (and what is below it) into that scene.
---@param path string Relative to assets/
function engine.loadSceneAdditive(path) end

---Removes an open scene: its entities (and their children) are destroyed at the end of the frame, and its collision
---layers go. The only open scene is never unloaded (engine.loadScene replaces it). If it was the active scene, the first
---one still open becomes it; if it held the active camera, the first camera of the others takes the view.
---@param path string The file as it was opened
---@return boolean ok false when no such scene is open, or it is the only one
function engine.unloadScene(path) end

---The open scenes' files, in the order they were opened.
---@return string[]
function engine.loadedScenes() end

---Makes an open scene the active one.
---@param path string The file as it was opened
---@return boolean ok false when that file is not open
function engine.setActiveScene(path) end

---Whether a loadScene or loadSceneAdditive is still waiting for its models (the old scenes keep running until they are ready).
---@return boolean
function engine.isLoadingScene() end

---Whether a teleport (Entity:teleport) waits for the areas at its destination (the game is held meanwhile).
---@return boolean
function engine.isTeleporting() end

---How far a loadScene is, from 0 to 1: the share of the scene's models that are read (1 when none is loading). The
---scene's entities are made in the last frame, in one step, and textures upload as they are first drawn: neither is counted.
---@return number
function engine.sceneLoadProgress() end

---Reads a model on a worker thread, so creating it later (engine.create, engine.spawn) does not stall a frame.
---@param path string Relative to assets/
function engine.preload(path) end

---What engine.addDecal sticks on.
---@class DecalOptions
---@field position vec3 On the surface
---@field normal? vec3 Of the surface there. Defaults to vec3(0, 1, 0)
---@field texture? string Relative to assets/, transparent at its borders; without one, just the color
---@field normalMap? string Relative to assets/
---@field color? vec3 Times the texture
---@field opacity? number 0 to 1 (the default)
---@field size? number World units across. Defaults to 1
---@field width? number In place of size, across
---@field height? number In place of size, from its bottom to its top
---@field depth? number How far in and out of the surface it reaches, for what is not flat. Defaults to half its size
---@field rotation? number Degrees around the normal; any without it. At 0 its top is up on a wall
---@field maxAngle? number Degrees that what it wraps around can be turned away. Defaults to 70
---@field blend? "lit"|"multiply" "lit" (the default) covers the surface; "multiply" darkens it, keeping its look
---@field roughness? number Defaults to 0.9
---@field metallic? number Defaults to 0
---@field life? number Seconds it lasts; 0 (the default) until it makes room for another
---@field fade? number Seconds of its life it takes to fade out. Defaults to 1
---@field entity? Entity Only on this one

---Sticks a picture on the surfaces around a place: a bullet hole, blood, soot. It goes along with what it is on, and
---away with it; on an animated model it bends with the bones, from the pose it was stuck on in. All go when the scene
---is replaced.
---@param options DecalOptions
---@return integer|nil id For engine.removeDecal; nil when there is no surface there
function engine.addDecal(options) end

---Takes off a decal that engine.addDecal stuck on; false if it was gone.
---@param id integer
---@return boolean
function engine.removeDecal(id) end

---Takes off every decal that engine.addDecal stuck on.
function engine.clearDecals() end

---How many decals engine.addDecal stuck on are there.
---@return integer
function engine.decalCount() end

---How many there can be before the oldest goes: 256 by default, 1024 at most; 0 turns them off.
---@param count integer
function engine.setMaxDecals(count) end

---Whether the developer's tools are on: the editor (F2), the debug keys and the command line options. Off in a game
---exported for players (the launcher's Export), so a game can leave its own cheats and debug drawing out there too.
---@return boolean
function engine.developerTools() end

---How many decals there can be.
---@return integer
function engine.maxDecals() end

---Saves a BMP of the next frame.
---@param path string
---@param delay? number Seconds to wait after start-up first. Defaults to 0
---@param quitAfter? boolean Closes the game afterwards. Defaults to false
function engine.screenshot(path, delay, quitAfter) end

---The ray from the active camera through a point of the window, for picking. Takes window coordinates, so
---`engine.screenRay(input.mouse())` works as it is.
---@param x number
---@param y number
---@return vec3|nil origin
---@return vec3|nil direction Unit length; nil with both when there is no active camera
function engine.screenRay(x, y) end

---The nearest visible model under a point of the window (triangle accurate, unlike physics bodies):
---`local hit = engine.pick(input.mouse())`.
---@param x number
---@param y number
---@return RaycastHit|nil
function engine.pick(x, y) end

---Sets the window's title.
---@param title string
function engine.setTitle(title) end

---Resizes the window, in window units (points on a Retina screen, pixels elsewhere; not framebuffer pixels). Does
---nothing for a size that is not positive. In fullscreen it is the size the window takes when it leaves it.
---@param width integer
---@param height integer
function engine.setWindowSize(width, height) end

---The window's size in window units, after the system applied the last setWindowSize.
---@return integer width
---@return integer height
function engine.windowSize() end

---Window sizes that fit the display the window is on (usable area, without taskbar or menu bar, and room for the
---window's title bar), smallest first: the common 16:9 sizes (the display's own size is what fullscreen is for). On a
---display smaller than all of them, the window's current size. Never empty.
---@return { width: integer, height: integer }[]
function engine.resolutions() end

---The 3D scene is drawn at the framebuffer's pixels times this scale. Below 1 is faster: the picture is stretched onto
---the window linearly, by FSR 1 when it is on and TAA is off, or rebuilt at the window's size by TAAU when TAA is on.
---Above 1 is sharper (supersampling). Clamped to 0.5 to 2; 1 by default. The editor and the game UI keep drawing at
---the framebuffer's own size.
---@param scale number
function engine.setRenderScale(scale) end

---The render scale (0.5 to 2).
---@return number
function engine.renderScale() end

---Dynamic resolution, off by default: while on, the scene is drawn below the render scale (never above it) when the GPU
---cannot keep up with `targetFps` (20 to 240, 60 by default), down to `minScale` (0.5 to 1, 0.6 by default), and goes
---back up when there is room. Pass true or false, or a table: only the fields given change.
---@param options boolean|{ enabled?: boolean, targetFps?: number, minScale?: number }
function engine.setDynamicResolution(options) end

---The dynamic resolution settings in use.
---@return { enabled: boolean, targetFps: number, minScale: number }
function engine.dynamicResolution() end

---The render scale the scene is drawn at now: `engine.renderScale()`, or below it while dynamic resolution lowers it.
---@return number
function engine.currentRenderScale() end

---@class engine.ProfileEntry
---@field name string                 the stage ("physics", "opaque")
---@field path string                 names from the top of the tree: "frame/update/physics"
---@field depth integer               0 for the top; deeper rows are inside the row above them with a lower depth
---@field cpuMs number                CPU milliseconds, a moving average over the recent frames
---@field cpuMax number               the worst of the last 120 frames
---@field gpuMs number|nil            GPU milliseconds for render passes; nil elsewhere, and where the driver has no
---                                   timer queries or the result is not in yet (it comes a few frames late)
---@field gpuMax number|nil

---Turns the frame profiler on or off. Off by default (then a stage costs almost nothing); it also records while the
---editor's Profiler panel (`showProfiler`) or the performance overlay (`showStats`, F5) is up.
---`gpu = false` times the CPU only: the GPU's times cost some of their own (on macOS close to 0.1 ms a pass), so measure
---the CPU side without them.
---@param on boolean
---@param gpu? boolean  true by default
function engine.setProfiling(on, gpu) end

---Whether `engine.setProfiling(true)` is in effect (not whether the panel or the overlay turned it on).
---@return boolean
function engine.profiling() end

---Where the frame's time went, as a list of rows in the order of a tree (see `depth`): "frame" holds "update" (input,
---physics, scripts...) and "render" (shadows, ssao, opaque, sky, transparent, post, game ui...) and "swap", the wait for
---the buffer swap. Empty until a frame was recorded, so turn it on a frame or two before reading.
---@return engine.ProfileEntry[]
function engine.profile() end

---The scene's size in pixels now: the framebuffer's size (the window's, times its pixel density) times the render
---scale.
---@return integer width
---@return integer height
function engine.renderResolution() end

---Multisample antialiasing of the 3D scene: 0 (off), 2, 4 or 8 samples per pixel. Other numbers snap down to one of
---these (1 and below mean off). A GPU without that count gives the next one up it has, or its most: every GPU has 4, a
---few have no 2. 2 by default. Changing it remakes the scene targets;
---`engine.renderResolution()` and shadow maps are not affected. While it is on, the edges of cut-out surfaces
---(alpha-mask materials, custom shaders that call `cutBelow`) are smoothed too.
---@param samples integer
function engine.setMsaa(samples) end

---The MSAA sample count in use: 0 (off), 2, 4 or 8 (what the GPU allows).
---@return integer
function engine.msaa() end

---FXAA 3.11 on the tone mapped image, before the upscale and the final composite. Off by default.
---@param enabled boolean
function engine.setFxaa(enabled) end

---Whether FXAA is on.
---@return boolean
function engine.fxaa() end

---Turns temporal antialiasing on or off; off by default. It smooths over several frames, so it also calms what shimmers
---(thin things, bright specks), which MSAA does not, at the cost of a little sharpness. When the render scale (or
---dynamic resolution) is below 1, TAA automatically upscales to display resolution (TAAU) in place of FSR 1 and keeps
---its history across scale changes. Works with or without MSAA and FXAA.
---@param enabled boolean
function engine.setTaa(enabled) end

---Whether temporal antialiasing is on.
---@return boolean
function engine.taa() end

---How much the picture is sharpened while TAA (or TAAU) is on, 0 (not at all) to 1, clamped; 0.5 by default.
---@param amount number
function engine.setTaaSharpness(amount) end

---TAA's sharpness (0 to 1).
---@return number
function engine.taaSharpness() end

---AMD FidelityFX Super Resolution 1 (EASU upscale, RCAS sharpening) in place of the linear stretch while the render
---scale is below 1 and TAA is off; at 1 or above, or whenever TAA is on (which uses TAAU instead), it does nothing.
---Off by default.
---@param enabled boolean
function engine.setFsr(enabled) end

---Whether FSR is turned on (it only upscales while the render scale is below 1).
---@return boolean
function engine.fsr() end

---FSR's RCAS sharpening in stops of attenuation, 0 (sharpest) to 2 (mildest), clamped. 0.2 by default.
---@param stops number
function engine.setFsrSharpness(stops) end

---FSR's sharpness (0 to 2).
---@return number
function engine.fsrSharpness() end

---Sets the level-of-detail bias. Models far enough that a simplified version of their mesh differs from the original by
---under about a pixel times the bias are drawn with it (meshes of 1000 triangles or more get up to three, made when
---they load). 1 by default; above 1 takes coarser versions sooner (faster, less exact), below 1 later, 0 turns them
---off. Clamped to 0 to 8. The player's choice in the options overrides it.
---@param bias number
function engine.setLodBias(bias) end

---The level-of-detail bias (0 to 8).
---@return number
function engine.lodBias() end

---The height of the ground (a terrain) at a place, or nil where there is none.
---@param x number
---@param z number
---@return number?
function engine.terrainHeight(x, z) end

---The layer the ground is painted with at a place, 1 to 4, or nil where there is none: for footsteps, say.
---@param x number
---@param z number
---@return integer?
function engine.terrainLayer(x, z) end

---Turns impostors on or off. On by default: detailed models that are far away are drawn as flat pictures of themselves,
---which cost next to nothing. Off draws their meshes (to compare).
---@param enabled boolean
function engine.setImpostors(enabled) end

---Whether impostors are on.
---@return boolean
function engine.impostors() end

---Turns occlusion culling on or off. On by default: models completely hidden behind large opaque ones (walls, floors,
---big props) are not drawn by the camera's passes, which saves the most in interiors; shadows are not affected and the
---picture stays the same. Off draws everything the camera could see (to compare). The player's choice in the options
---overrides it.
---@param enabled boolean
function engine.setOcclusionCulling(enabled) end

---Whether occlusion culling is on.
---@return boolean
function engine.occlusionCulling() end

---Turns ambient occlusion (SSAO) on or off. It darkens the ambient light in creases and where objects meet the floor
---(never direct lights or emission); on by default. The player's choice in the pause menu overrides a project's
---`"graphics"` setting.
---@param enabled boolean
function engine.setSsao(enabled) end

---Whether ambient occlusion is on.
---@return boolean
function engine.ssao() end

---Ambient occlusion settings. Every field is optional: only those given change.
---@class SsaoOptions
---@field radius? number How far from a point geometry can shade it, in world units (0.05 to 10, default 0.5)
---@field intensity? number The AO's power (0 to 4, default 1; 0 turns it off)
---@field quality? "low"|"medium"|"high" Samples per pixel: 8, 16 or 32 (default "medium")
---@field method? "ssao"|"gtao" How it is computed: GTAO is closer to how light really gets into corners, with no dark halos (default "ssao")
---@field halfResolution? boolean Computed at half the render size, about 4x cheaper (default true)

---Changes the ambient occlusion settings, clamped to their limits. The scene's Skybox keeps radius and intensity, so a
---level can carry its own (they are saved with the scene).
---@param options SsaoOptions
function engine.setSsaoSettings(options) end

---The ambient occlusion settings, all fields.
---@return SsaoOptions
function engine.ssaoSettings() end

---Sets the player permission flag for screen-space reflections (SSR); on by default. SSR runs only when the scene's
---Skybox also enables it (a scene without a Skybox has no SSR). Never modifies the scene's Skybox.
---@param enabled boolean
function engine.setSsr(enabled) end

---Whether the player setting permits screen-space reflections (default true).
---@return boolean
function engine.ssr() end

---Whether screen-space reflections are effectively active for the current scene (player flag AND scene Skybox).
---@return boolean
function engine.ssrActive() end

---Screen-space reflection settings. Every field is optional: only those given change.
---@class SsrOptions
---@field quality? "low"|"medium"|"high" Ray march steps: 16, 32 or 64 plus 5 refinement steps (default "medium"). The player's, the same in every scene
---@field maxDistance? number World units a reflection ray travels (1 to 200, default 30)
---@field thickness? number How thick depth buffer surfaces are treated as, in world units (0.01 to 5, default 0.3)
---@field maxRoughness? number Rougher surfaces receive no SSR; faded from 0.6 of this down to 0 at it (0 to 1, default 0.5)
---@field intensity? number How much SSR replaces the probes where a hit is found (0 to 1, default 1)
---@field halfResolution? boolean Traced at half the render size then upsampled with a depth-aware filter (default true). The player's too

---Changes the screen-space reflection settings, clamped to their limits. All but `quality` and
---`halfResolution` are the scene's, saved in its Skybox when there is one.
---@param options SsrOptions
function engine.setSsrSettings(options) end

---The screen-space reflection settings, all fields.
---@return SsrOptions
function engine.ssrSettings() end

---Borderless fullscreen at the desktop's size; the window comes back at its old size when it is turned off.
---@param enabled boolean
function engine.setFullscreen(enabled) end

---Whether the window is fullscreen.
---@return boolean
function engine.isFullscreen() end

---@alias engine.Toggle
---| "freeCamera"          # the player flies the camera (WASD + mouse) instead of the game; off by default
---| "freeCameraVertical"  # the free camera also moves up and down (Space / Q); on by default
---| "cursorLock"          # the mouse is held by the window, for looking around
---| "wireframe"
---| "showUI"              # the editor (F2)
---| "shadows"
---| "showStats"           # the performance overlay (F5)
---| "vsync"
---| "paused"              # the simulation stops; the camera and UI keep going
---| "gammaCorrect"
---| "uiDebugger"          # the game UI debugger (F9)
---| "bloom"
---| "showProfiler"        # the editor's Profiler panel (it records while it is open; needs showUI)

---Turns one of the engine's switches on or off, the same ones the F keys and the editor's Settings change. An unknown
---name is an error that lists the known ones.
---@param name engine.Toggle
---@param on boolean
function engine.setToggle(name, on) end

---Whether one of the engine's switches is on.
---@param name engine.Toggle
---@return boolean
function engine.isToggled(name) end

---Closes the game at the end of this frame.
function engine.quit() end

---Sets the color behind everything (the skybox panorama, if there is one, draws over it). It is kept in the scene file
---(on the first Skybox component, which this adds when there is none) and shows in the editor.
---@param color vec3 0-1 per channel; black until set
function engine.setSkyColor(color) end

---The sky color.
---@return vec3
function engine.skyColor() end

---Settings for engine.setFog. Everything is optional.
---@class FogOptions
---@field enabled? boolean Defaults to true when a table is given
---@field color? vec3 The fog color; without one the fog takes the sky color (engine.setSkyColor), so distant things fade into the sky
---@field matchSky? boolean Take the sky color (the default until a `color` is given)
---@field mode? "linear"|"exponential" "linear" is clear up to `start` and solid from `finish`; "exponential" thickens smoothly with `density`
---@field start? number Linear: distance from the camera where it begins. Defaults to 10
---@field finish? number Linear: distance where it is solid. Defaults to 100
---@field density? number Exponential: per world unit, about 0.02 is gentle. Defaults to 0.02

---Fog for the scene, kept in the scene file with the sky and shown in the editor's Skybox panel. Lit things blend toward
---the fog color with distance; particles fade out. Only the fields given change; `false` turns it off.
---@param settings FogOptions|false
function engine.setFog(settings) end

---The fog's settings. `color` is the sky color while `matchSky` is true.
---@return FogOptions
function engine.fog() end

---Settings for engine.setVolumetricFog. Everything is optional.
---@class VolumetricFogOptions
---@field enabled? boolean Defaults to true when a table is given
---@field color? vec3 How much of each color of the light it scatters. Defaults to white
---@field density? number Per world unit: the default, 0.02, hides most of what is 100 away
---@field height? number In the world: up to here it is as dense as that, and above it thins out. Defaults to 0
---@field falloff? number How fast it thins out above that, per unit; 0 is the same everywhere. Defaults to 0.1
---@field anisotropy? number How much brighter it is looking toward the light: 0 the same from everywhere, up to 0.95. Defaults to 0.5
---@field distance? number How far from the camera it is drawn. Defaults to 120
---@field ambient? number How much of the scene's ambient light it takes. Defaults to 1

---Fog that the lights show in: shafts of sunlight, cones around lamps, with their shadows. Another thing than
---engine.setFog, which only fades what is far into a color and costs nothing. Kept in the scene file with the sky. Only
---the fields given change; `false` turns it off.
---@param settings VolumetricFogOptions|false
function engine.setVolumetricFog(settings) end

---The volumetric fog's settings.
---@return VolumetricFogOptions
function engine.volumetricFog() end

---How finely volumetric fog is drawn, in scenes that have it; "medium" by default. This is the player's, for speed.
---@param quality "off"|"low"|"medium"|"high"
function engine.setVolumetricFogQuality(quality) end

---How finely volumetric fog is drawn.
---@return "off"|"low"|"medium"|"high"
function engine.volumetricFogQuality() end

---Light added to everything lit, from nowhere: color times intensity (an intensity of 0 adds nothing, which is how scenes
---start). Lights have no ambient of their own; this and the sky's lighting are the fill. Kept in the scene file with the sky.
---@param color vec3 0-1 per channel
---@param intensity? number Defaults to 1
function engine.setAmbient(color, intensity) end

---The scene's ambient light.
---@return vec3 color
---@return number intensity
function engine.ambient() end

---How strongly the sky lights the scene: objects get diffuse light and reflections from the skybox panorama (or evenly from
---the sky color when there is no image, so a black sky adds nothing). 1 by default; 0 turns it off. Kept in the scene
---file with the sky.
---@param intensity number
function engine.setEnvironmentIntensity(intensity) end

---The sky's lighting intensity.
---@return number
function engine.environmentIntensity() end

---Captures every cubemap of the open scenes and writes each one's file (assets/probes/<scene file name>/<entity
---name>.probe), setting its bakedPath; saving the scene then keeps the paths. Returns how many were baked. Writes nothing
---(returns 0) while the editor is testing. See also Entity:refreshCubemap.
---@return integer
function engine.bakeCubemaps() end

---How many cubemaps are lighting the scene now (those with data that are not hidden).
---@return integer
function engine.cubemapCount() end

---How many cubemap captures were made since the game started (when scenes load, and refresh and bake calls).
---@return integer
function engine.cubemapCaptures() end

---Bakes the lighting of the open scenes: their lightmaps and light probe volumes (the "Lightmap" and "LightProbeVolume"
---components, made in the editor) get the light that the static models receive and bounce from the "mixed" and "baked"
---lights and the sky, and their files are written. Takes seconds to minutes: a tool, not something to call in play.
---Returns how many lightmaps and volumes it baked; 0 while the editor is testing.
---@return integer
function engine.bakeLighting() end

---Forgets the baked lighting of the open scenes. Returns how many lightmaps and volumes had one.
---@return integer
function engine.clearLighting() end

---Whether a static model, a mixed or baked light, the sky or the lightmap or light probe volume itself changed since it
---was baked.
---@param volume Entity The one with the Lightmap or LightProbeVolume
---@return boolean
function engine.isLightingStale(volume) end

---The box that holds the models of an open scene, in the world: what to put in a world file's "bounds" (see `streaming`).
---nil when the scene is not open or has no model.
---@param path string The file as it was opened
---@return { min: vec3, max: vec3 }|nil
function engine.sceneBounds(path) end

-- streaming ----------------------------------------------------------------------------------------------------------

---One area of the active scene.
---@class StreamingArea
---@field scene string The area's scene file path
---@field load "always"|"distance"|"script" Load mode: with the scene, by distance from the focus, or via streaming.load/unload
---@field state "unloaded"|"loading"|"loaded"|"unloading"
---@field distance number From the focus to the area's box (0 inside it); -1 when there is no focus or no bounds
---@field min vec3
---@field max vec3
---@field loadDistance number
---@field unloadDistance number

---Area streaming for the active scene: a scene lists its areas (`areas` in the scene file, format version 3), each
---with a load mode:
--- - `"always"`: loaded with the scene (loading screen waits), never streamed out.
--- - `"distance"`: streamed in/out by distance from the scene's `focus` entity (or active camera) using its `bounds`
---   box (`engine.sceneBounds` measures one) and `loadDistance` / `unloadDistance`.
--- - `"script"`: never loaded by distance; only `streaming.load(area)` loads it and `streaming.unload(area)` (or its
---   owning entity being destroyed) unloads it.
---The active scene, the scene the focus is in and, in the editor, an area with unsaved changes are never unloaded by
---distance. Nothing starts while the game is frozen in the editor. The game script gets `onAreaLoaded(scene)` and
---`onAreaUnloaded(scene)`.
---@class streaming
streaming = {}

---Starts streaming a legacy world file (relative to assets/), applying its areas to the current scene until the next
---scene switch. Distances are measured from `focus`, or from the camera without one. false when the file is not a
---valid world (streaming.error() says why; streaming already active goes on).
---@param world string
---@param focus? Entity
---@return boolean
function streaming.start(world, focus) end

---Stops distance streaming. Loaded areas stay open unless `unloadAreas` is true, in which case loaded `distance` areas
---unload (`always` areas and the active scene stay).
---@param unloadAreas? boolean
function streaming.stop(unloadAreas) end

---Whether area streaming is active for the current scene.
---@return boolean
function streaming.isActive() end

---Measures distances from this entity from now on; nil goes back to the camera.
---@param focus? Entity
function streaming.setFocus(focus) end

---Loads a `script` area of the active scene. Returns false with a warning for `distance` or `always` areas (or unknown
---areas). When called from an entity's script, the area belongs to that entity and unloads automatically when the entity
---is destroyed; from the game script, C++ or `--script`, it is global until `streaming.unload` or a scene switch.
---@param area string The area's scene path
---@return boolean
function streaming.load(area) end

---Unloads a `script` area of the active scene. Returns false with a warning for `distance` or `always` areas (or if
---not loaded / is the active scene).
---@param area string The area's scene path
---@return boolean
function streaming.unload(area) end

---The active scene's areas and where they stand now (empty when none).
---@return StreamingArea[]
function streaming.areas() end

---Why the last streaming start failed ("" after one that worked).
---@return string
function streaming.error() end

-- game ---------------------------------------------------------------------------------------------------------------

---State shared by every script; it starts empty again when the game stops and plays again.
---@type table<string, any>
game = {}

-- camera -------------------------------------------------------------------------------------------------------------

---The active camera.
---@class camera
camera = {}

---Points the camera from a position at a target (does nothing while the free camera in Settings is on). A lookAt
---made in a frame wins over camera.follow for that frame.
---`up` is what the top of the screen points at (the world's up when left out), so the camera can roll: banking by
---`r` radians around the line of sight is `camera.lookAt(from, target, vec3(math.sin(r), math.cos(r), 0))` for a
---camera that looks along -Z. Only the part of `up` across the view counts. A lookAt without `up` straightens the view.
---@param from vec3
---@param target vec3
---@param up? vec3
function camera.lookAt(from, target, up) end

---What the top of the screen points at (a unit vector; it tilts when lookAt was given an `up`).
---@return vec3
function camera.up() end

---Options for camera.follow. Everything is optional.
---@class CameraFollowOptions
---@field offset? vec3 Where the camera sits from the target: x to its right, y up, z behind it. Defaults to vec3(0, 4, 7)
---@field lookAhead? number How far in front of the target (along its facing) the camera looks. Defaults to 0
---@field smoothing? number Seconds the camera takes to catch up, for position and rotation together. 0 (the default) is rigid
---@field positionSmoothing? number Same, for the position only (wins over smoothing)
---@field rotationSmoothing? number Same, for the target's facing and the point looked at (wins over smoothing)
---@field followRotation? boolean The offset turns with the target, staying behind it. Defaults to true; false keeps the offset in world axes
---@field avoidWalls? boolean Comes closer when a wall (a static or kinematic body, or terrain) is between the target and the camera, and goes back smoothly when it is clear. Defaults to false
---@field orbit? boolean Turns around the target with the mouse (while the cursor is captured, or the right button is held) and the gamepad's right stick
---@field orbitSensitivity? number Degrees per pixel of mouse movement. Defaults to 0.15
---@field orbitSpeed? number Degrees per second at full stick. Defaults to 120
---@field lockTag? string camera.lockOn() picks among the entities with this tag. Defaults to "lockable"
---@field lockRange? number How far from the followed entity a target can be picked. Defaults to 15
---@field lockBreakRange? number Farther than this, the lock lets go. Defaults to 20
---@field lockHeight? number The point looked at, this far above the target's position. Defaults to 0.5
---@field lockLostSight? number Seconds out of sight (behind a wall) before the lock lets go. Defaults to 2

---Makes the active camera trail an entity, from behind, after physics and scripts have moved it (so it does not
---jitter). Replaces the camera's follow settings and lets a lock-on go; for the target it already follows, an orbiting
---camera keeps its direction. It stands aside while the free camera in Settings is on, and
---camera.lookAt in the same frame wins. It survives engine.loadScene: the request (target name and options) is put on the
---new scene's camera, found by name, unless that camera has a CameraRig of its own in the scene file, which wins (the
---request stays for later scenes). camera.stopFollow forgets it.
---Also a CameraRig component in the scene file, edited in the Properties panel.
---@param target Entity
---@param options? CameraFollowOptions
function camera.follow(target, options) end

---Stops following (removes the camera's rig); the camera stays where it is.
function camera.stopFollow() end

---Lock-on: the camera, following an entity (camera.follow), keeps a target in view from behind it, looking toward it.
---With no argument it picks the target: of the entities tagged lockTag ("lockable") within lockRange and in sight,
---the one nearest the middle of the screen. With one, it takes that entity (no tag or range needed). Returns the
---target, or nil when there is none. While locked, a quick mouse flick or the right stick pushed to a side switches
---targets, and the lock lets go when the target is destroyed, loses the tag, gets farther than lockBreakRange or
---stays out of sight lockLostSight seconds. Every change is told as onLockChanged(self, target) to the followed
---entity's script and onLockChanged(target) to the game script (target nil when it let go).
---@param target? Entity
---@return Entity|nil
function camera.lockOn(target) end

---Lets go of the lock-on target.
function camera.unlock() end

---The lock-on target, or nil.
---@return Entity|nil
function camera.lockTarget() end

---Whether the camera is locked on a target.
---@return boolean
function camera.isLocked() end

---Switches the lock-on target to the next one to the left (direction < 0) or right (> 0) on screen; false when there
---is none that way.
---@param direction integer
---@return boolean
function camera.switchLockTarget(direction) end

---Whether the active camera has a follow rig.
---@return boolean
function camera.isFollowing() end

---Where the camera is.
---@return vec3
function camera.position() end

---The direction the camera looks at.
---@return vec3
function camera.forward() end

---Shakes what is seen: up to `degrees` (1 is a blow, 3 an explosion), dying away over `seconds` of real time (a hit stop does
---not hold it still, the pause does). Shakes add up, to 15 degrees at most. The camera itself does not move:
---camera.position(), camera.forward() and what follows it stay as they are.
---@param degrees number
---@param seconds? number Defaults to 0.3
---@param frequency? number About how many times a second it changes direction. Defaults to 12
function camera.shake(degrees, seconds, frequency) end

---Ends every shake at once.
function camera.stopShake() end

---The vertical field of view in degrees.
---@return number
function camera.fov() end

---How far the camera sees, in world units.
---@return number
function camera.viewDistance() end

---Sets how far the camera sees, in world units (100 unless the scene says otherwise); nothing further is drawn.
---@param distance number
function camera.setViewDistance(distance) end

---How far the sun's shadows go, in world units.
---@return number
function camera.shadowDistance() end

---Sets how far the sun's shadows go (80 unless the scene says otherwise). Farther is less sharp up close.
---@param distance number
function camera.setShadowDistance(distance) end

---Sets the vertical field of view in degrees (between 1 and 179).
---@param degrees number
function camera.setFov(degrees) end

-- time ---------------------------------------------------------------------------------------------------------------

---Game time (what onUpdate's dt measures: it stands still while paused) and timers.
---@class time
time = {}

---The speed of time: 1 is normal, 0.5 slow motion, 0 stands still.
---@return number
function time.scale() end

---Sets the speed of time: 1 is normal, 0.5 slow motion, 0 stands still.
---@param scale number
function time.setScale(scale) end

---Whether the game is paused (like F7 and the pause menu).
---@return boolean
function time.isPaused() end

---Pauses or resumes the game.
---@param paused boolean
function time.setPaused(paused) end

---Seconds of game time since the game started.
---@return number
function time.elapsed() end

---Seconds of game time this frame took (onUpdate's dt).
---@return number
function time.delta() end

---Calls a function once after some seconds of game time. From an entity script, the timer is cancelled when the entity goes.
---@param seconds number
---@param action fun()
---@return integer handle For time.cancel
function time.after(seconds, action) end

---Calls a function every so many seconds of game time. From an entity script, the timer is cancelled when the entity goes.
---@param seconds number
---@param action fun()
---@return integer handle For time.cancel
function time.every(seconds, action) end

---Stops a timer (nothing for one that already ran).
---@param handle integer
function time.cancel(handle) end

-- tween --------------------------------------------------------------------------------------------------------------

---Easing curves for tweens: how the speed changes from start to end.
---"Back" pulls back first (in) or overshoots the end and settles (out), "Elastic" swings like a spring and "Bounce"
---bounces like a ball; they leave the start-to-end range on the way, and still end exactly on the value.
---@alias Easing "linear"|"easeInQuad"|"easeOutQuad"|"easeInOutQuad"|"easeInCubic"|"easeOutCubic"|"easeInOutCubic"|"easeInSine"|"easeOutSine"|"easeInOutSine"|"easeInBack"|"easeOutBack"|"easeInOutBack"|"easeInElastic"|"easeOutElastic"|"easeInOutElastic"|"easeInBounce"|"easeOutBounce"|"easeInOutBounce"

---Animates an entity's properties or a number over time, on game time (a paused game holds them). The end value is
---reached exactly.
---@class tween
tween = {}

---Moves a property of the entity from what it is now to a value: "position", "rotation" (degrees) or "scale" take a
---vec3 (a number for all three axes), "color" a vec3 (the entity needs a model), "emission" a vec3 glow color (needs a
---model; its strength stays as it is, or 1 if it did not glow), "intensity" a number for the entity's Light (needs one).
---A tween of the same property that is running is replaced; one whose entity is destroyed stops without calling onComplete. Tweening the position of a
---dynamic body fights the physics.
---```lua
---tween.to(self, "position", vec3(0, 5, 0), 0.5, "easeOutQuad", function() self:destroy() end)
---```
---@param entity Entity
---@param property "position"|"rotation"|"scale"|"color"|"emission"|"intensity"
---@param value vec3|number
---@param seconds number
---@param easing? Easing Defaults to "linear"
---@param onComplete? fun()
---@return integer handle For tween.cancel (0 if nothing started)
function tween.to(entity, property, value, seconds, easing, onComplete) end

---Calls a function every frame with a number going from `from` to `to` (ending exactly on `to`). From an entity script,
---the tween is cancelled when the entity goes.
---@param from number
---@param to number
---@param seconds number
---@param easing? Easing Defaults to "linear"
---@param onValue fun(value: number)
---@param onComplete? fun()
---@return integer handle For tween.cancel
function tween.value(from, to, seconds, easing, onValue, onComplete) end

---Stops a tween where it is, without calling onComplete (nothing for one that already finished).
---@param handle integer
function tween.cancel(handle) end

-- input --------------------------------------------------------------------------------------------------------------

---Actions and axes (assets/input.json) and raw keys, named as SDL names them ("Space", "Left Shift").
---@class input
input = {}

---The strongest value of an axis's bindings.
---@param name string
---@return number
function input.axis(name) end

---Whether an action is held down.
---@param name string
---@return boolean
function input.down(name) end

---Whether an action went down this frame.
---@param name string
---@return boolean
function input.pressed(name) end

---Whether an action was let go this frame.
---@param name string
---@return boolean
function input.released(name) end

---Whether a key is held down (false for a name SDL does not know).
---@param name string
---@return boolean
function input.key(name) end

---Whether a key went down this frame.
---@param name string
---@return boolean
function input.keyPressed(name) end

---Whether a key came up this frame.
---@param name string
---@return boolean
function input.keyReleased(name) end

---The cursor's position in window pixels (top-left origin).
---@return number x
---@return number y
function input.mouse() end

---Whether a mouse button went down this frame.
---@param button? integer 1 left, 2 middle, 3 right. Defaults to 1
---@return boolean
function input.click(button) end

---Whether a mouse button came up this frame.
---@param button? integer 1 left, 2 middle, 3 right. Defaults to 1
---@return boolean
function input.mouseReleased(button) end

---Whether a mouse button is held down.
---@param button? integer 1 left, 2 middle, 3 right. Defaults to 1
---@return boolean
function input.mouseDown(button) end

---How far the wheel turned this frame (positive: away from you).
---@return number
function input.wheel() end

---How far the mouse moved this frame, in pixels (zero while a menu has the input): for mouse-look, with the mouse
---captured so it never reaches the window's edge.
---@return number dx To the right
---@return number dy Down
function input.mouseDelta() end

---Captures the mouse (hidden, held in the window, delta keeps moving) for mouse-look, or frees it for clicking menus.
---The same switch as Settings' "Cursor lock" (Right Alt), so the editor and the player can still flip it; the pause menu
---frees it while open and puts back what you asked for after. The engine starts with it captured. While captured, the
---game UI and the editor get no mouse.
---@param captured boolean
function input.captureMouse(captured) end

---Whether the mouse is captured.
---@return boolean
function input.isMouseCaptured() end

---Shows or hides the cursor while the mouse is free (a game that draws its own). It is shown anyway while the pause
---menu is open and the editor panels (F2) are.
---@param visible boolean
function input.showCursor(visible) end

---Whether the cursor is meant to be shown.
---@return boolean
function input.isCursorVisible() end

---Starts text entry, e.g. a name: typed characters (and Backspace, UTF-8 aware) go to input.text() instead of the game.
---While it is on, keys and actions read as idle (W does not walk while a name is typed), except Backspace, Delete,
---Enter, Escape, Tab, the arrows, Home, End and the F keys, which input.keyPressed still sees (Enter to finish).
---@param initial? string The text to start from. Defaults to ""
---@param maxLength? integer Most characters allowed. Defaults to no limit
function input.startText(initial, maxLength) end

---Ends text entry; input.text() keeps what was typed until the next start.
function input.stopText() end

---Whether text entry is on.
---@return boolean
function input.isTextActive() end

---The text typed so far, with Backspace applied.
---@return string
function input.text() end

---Replaces the text typed so far.
---@param text string
function input.setText(text) end

---Only what was typed this frame, for a buffer of your own.
---@return string
function input.typed() end

---Rumbles the connected gamepads: `low` is the big motor (a deep rumble), `high` the small one (a buzz), 0 to 1 each, for
---some seconds of real time (a pause does not hold it). A new call replaces the one running.
---@param low number
---@param high number
---@param seconds? number Defaults to 0.2
---@return boolean taken Whether a gamepad that can rumble took it (false with none connected)
function input.rumble(low, high, seconds) end

---Stops the rumble.
function input.stopRumble() end

---Simulates a key going down (or up with `down = false`), for tests, demos and automation. It is pushed as an SDL
---event and read by the next frame like a real key press, so actions (`input.pressed`), `input.key`, the game UI and
---the editor's panels all react as they do to the keyboard. A key stays down until you simulate its release.
---@param name string SDL's key name: "Space", "Left Shift", "A", "Escape"
---@param down? boolean Defaults to true
function input.simulateKey(name, down) end

---Simulates a mouse button going down or up, at the position the last input.simulateMouseMove left the cursor (for
---tests, demos and automation; the next frame reads it like a real click, so a UI button under the cursor is clicked).
---@param button? integer 1 left (the default), 2 middle, 3 right
---@param down? boolean Defaults to true
function input.simulateMouseButton(button, down) end

---Simulates the mouse moving to a position in window pixels (for tests, demos and automation).
---@param x number
---@param y number
function input.simulateMouseMove(x, y) end

---Simulates a gamepad's button or axis (for tests, demos and automation; the next frame reads it like a real one). A
---gamepad counts as connected from the first call on, and a button stays down until it is set to 0.
---@param name string As in a bindings file, without "gamepad:": "south", "start", "dpup", "leftx", "righttrigger"
---@param value? number 0 lets go of a button; an axis goes from -1 to 1. Defaults to 1
function input.simulateGamepad(name, value) end

---What the player used last, for the prompts of a HUD ("Press E" or "Press A"): a key, the mouse (a click or a
---movement) or a gamepad (a button, or a stick or trigger past half way).
---@return "keyboard"|"mouse"|"gamepad"
function input.device() end

---A line of a Controls screen: something the player can choose a key or a button for.
---@class InputControl
---@field id string For input.rebind: an action's name; an axis has two, its name with "-" and with "+"
---@field label string From the bindings file's "labels", else made from the name
---@field keyboard string The key or mouse button it reads now ("" for none)
---@field gamepad string The gamepad's button, named as on the one connected ("" for none)

---What the player can choose keys and buttons for: the two ways of each axis with keys, then the actions. A menu's
---Controls screen needs none of this (docs/ui.md): it is for a screen of your own.
---@return InputControl[]
function input.controls() end

---Waits for the next key or button and gives it to a control, in place of the one it had on that device; the control
---that had it gets this one's. What is pressed meanwhile reaches neither the game nor a menu. Escape and Start give up,
---and so does a button on an axis, which takes keys only. The choice is saved.
---@param control string The control's id
---@return boolean found False if there is no such control
function input.rebind(control) end

---The id of the control waiting for its key, or nil.
---@return string|nil
function input.rebinding() end

---Stops waiting, with nothing changed.
function input.cancelRebind() end

---Puts every control back to the game's own keys and buttons.
function input.resetBindings() end

---What to press for an action or an axis, on what the player used last ("E", "A / D", "Left stick"); "" for a name that
---has nothing there. For prompts: `ui.text("hint", input.label("use") .. " to open")`.
---@param name string
---@return string
function input.label(name) end

---Loads actions, axes and their labels from a JSON file; false if it cannot be read.
---@param path string Relative to assets/
---@return boolean
function input.bindings(path) end

-- physics ------------------------------------------------------------------------------------------------------------

---What physics.raycast found.
---@class RaycastHit
---@field entity Entity|nil
---@field point vec3
---@field normal vec3
---@field distance number
---@field bone? string entity:sweep only: the bone of the hurtbox hit, on an entity with hurtboxes (Entity:setHurtboxes)

---Physics bodies.
---@class physics
physics = {}

---Options for the physics queries: physics.raycast, physics.raycastBoxes, physics.overlapSphere and physics.overlapBox.
---@class RaycastOptions
---@field layers? string[] Only bodies on these collision layers count, e.g. {"enemy", "static"}; a name that is no layer is an error. Every layer without it
---@field ignore? Entity|Entity[] An entity (or a list of them) the query skips, e.g. `self` for a ray cast from the entity's own body
---@field characters? boolean Physics bodies only: let it hit character controllers too, as the character's entity. Defaults to false: rays pass through characters (and overlap queries leave them out)

---Casts a ray and returns the first thing it hits, or nil.
---@param origin vec3
---@param direction vec3
---@param distance? number Defaults to 1000
---@param options? RaycastOptions
---@return RaycastHit|nil
function physics.raycast(origin, direction, distance, options) end

---Like physics.raycast, for Collision boxes (`collision = true` in engine.create) instead of physics bodies. Takes `layers` and
---`ignore` (`characters` does nothing here).
---@param origin vec3
---@param direction vec3
---@param distance? number Defaults to 1000
---@param options? RaycastOptions
---@return RaycastHit|nil
function physics.raycastBoxes(origin, direction, distance, options) end

---The entities whose physics bodies overlap a sphere (sensors count), each once. The options are the raycast's: `layers`,
---`ignore`, and `characters` (character controllers are left out by default).
---@param center vec3
---@param radius number
---@param options? RaycastOptions
---@return Entity[]
function physics.overlapSphere(center, radius, options) end

---The entities whose physics bodies overlap a box (sensors count), each once. The options are the raycast's.
---@param center vec3
---@param halfExtents vec3 Half the box's size on each axis
---@param rotation? vec3 Euler angles in degrees, like an entity's `rotation`. Defaults to no rotation
---@param options? RaycastOptions
---@return Entity[]
function physics.overlapBox(center, halfExtents, rotation, options) end

---Sweeps a capsule from segment `fromStart..fromTip` to `toStart..toTip` (both translation and rotation), `radius`
---thick, and returns each hit entity once (earliest hit first) with its contact point and surface normal.
---@param fromStart vec3
---@param fromTip vec3
---@param toStart vec3
---@param toTip vec3
---@param radius number
---@param options? RaycastOptions
---@return RaycastHit[]
function physics.sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options) end

---Casts a ray against the triangles of visible models, and returns the nearest hit with the surface normal there, or nil.
---@param origin vec3
---@param direction vec3
---@param distance? number Unlimited without it
---@return RaycastHit|nil
function physics.raycastModels(origin, direction, distance) end

---Defines a collision layer (up to 32 in all; "default", "static", "player", "enemy", "projectile" and "trigger" always exist). Layers
---are for entity.layer, `layer =` in engine.create and the editor's dropdowns; a project can also list them in project.json:
---`"layers": { "names": ["water"], "ignore": [["enemy", "enemy"]] }`.
---@param name string
function physics.addLayer(name) end

---The names of the collision layers.
---@return string[]
function physics.layers() end

---Says whether things on two layers collide. Everything collides until told otherwise, e.g. physics.setLayersCollide("enemy", "enemy", false)
---makes enemies pass through each other, and ("projectile", "player", false) lets bullets through the player. It applies to physics bodies,
---characters and Collision boxes, and takes effect at once. A name that is no layer is an error.
---@param a string
---@param b string
---@param collide boolean
function physics.setLayersCollide(a, b, collide) end

---Whether things on two layers collide.
---@param a string
---@param b string
---@return boolean
function physics.layersCollide(a, b) end

---The current gravity.
---@return vec3
function physics.gravity() end

---Sets the gravity.
---@param gravity vec3
function physics.setGravity(gravity) end

---Whether bodies and characters are shown between the last two physics steps (smooth at any frame rate, up to one step
---late). On by default, off in --deterministic runs.
---@return boolean
function physics.interpolation() end

---Turns the smoothing between physics steps on or off; off, each frame shows the last step as it is (and at once).
---@param on boolean
function physics.setInterpolation(on) end

-- nav ----------------------------------------------------------------------------------------------------------------

---Options for nav.build. Everything is optional; without min and max the map covers the static bodies.
---@class NavBuildOptions
---@field min? vec3
---@field max? vec3
---@field cellSize? number Voxel width (default 0.2)
---@field agentRadius? number
---@field agentHeight? number
---@field maxSlope? number Degrees
---@field stepHeight? number
---@field minRegionArea? number Square units; islands of ground smaller than this are left out (default 8)

---Path finding over a navigation mesh made from the static and kinematic bodies.
---@class nav
nav = {}

---Builds the navigation map; returns whether it worked.
---@param options? NavBuildOptions
---@return boolean
function nav.build(options) end

---The points to walk, on the ground, or nil when there is no way (or no map).
---@param from vec3
---@param to vec3
---@return vec3[]|nil
function nav.path(from, to) end

---Whether a point is on walkable ground.
---@param point vec3
---@return boolean
function nav.walkable(point) end

---Builds again, now, only the tiles of the map that the box touches (after a door opened or a wall fell); returns
---whether it did (false without a map or outside it).
---@param min vec3
---@param max vec3
---@return boolean
function nav.rebuild(min, max) end

---The nearest walkable ground to a point within a distance (sideways), or nil. The ground is looked for from a step
---above the point down to an agent's height below it.
---@param point vec3
---@param maxDistance? number Defaults to 1
---@return vec3|nil
function nav.nearest(point, maxDistance) end

-- sound --------------------------------------------------------------------------------------------------------------

---Sound effects and music. Paths are relative to assets/.
---@class sound
sound = {}

---Plays a sound.
---@param path string
---@param volume? number Defaults to 1
---@param pitch? number Defaults to 1
---@return integer handle For sound.stop, sound.setVolume and sound.isPlaying (0: nothing played)
function sound.play(path, volume, pitch) end

---@class SoundPlayAtOptions
---@field occlusion? boolean Whether walls muffle this sound (defaults to true)

---Plays a sound from a position in the world.
---@param path string
---@param position vec3
---@param volume? number Defaults to 1
---@param pitch? number Defaults to 1 (the sound as recorded)
---@param options? SoundPlayAtOptions
---@return integer handle As sound.play returns
function sound.playAt(path, position, volume, pitch, options) end

---Stops a sound that is playing (nothing for one that ended).
---@param handle integer
function sound.stop(handle) end

---Changes the volume of a sound that is playing.
---@param handle integer
---@param volume number
function sound.setVolume(handle, volume) end

---Whether a sound is still playing.
---@param handle integer
---@return boolean
function sound.isPlaying(handle) end

---Reads a sound in the background, so its first play does not wait for the file.
---@param path string
function sound.preload(path) end

---Plays music as the base track of the music stack, replacing the base track there (it is audible at once unless a
---pushed track is over it, and then it waits under it). Started by an entity script, it stops when the entity goes (if
---it still plays). See sound.pushMusic for tracks over it.
---@param path string
---@param volume? number Defaults to 1
---@param loop? boolean Defaults to true
---@return integer handle For the music calls below, so a handle of replaced music leaves the newer alone (0: nothing played)
function sound.music(path, volume, loop) end

---Stops (cuts, no fade) a track of the music stack: the audible one, or the one of the handle if it is still in the stack.
---The track below the audible one then fades in.
---@param handle? integer
function sound.stopMusic(handle) end

---Changes the volume of the music playing now (or of the music of the handle, if it still plays).
---@param volume number
---@param handle? integer
function sound.setMusicVolume(volume, handle) end

---Whether the track plays: false once music that does not loop has ended, or for a handle that is no longer in the stack.
---A track held paused under a higher one still counts. Without a handle, the audible track.
---@param handle? integer
---@return boolean
function sound.isMusicPlaying(handle) end

---@class MusicPushOptions
---@field volume? number Defaults to 1
---@field loop? boolean Defaults to true
---@field priority? integer The highest priority plays; ties go to the newest. Defaults to 0; the base track (sound.music) is below any
---@field fade? number Seconds of the crossfade this push starts, and of the one back when it is popped. Defaults to 1; set, it also fades the track in over silence

---Pushes a music track over the stack and returns a handle. The audible track is the one with the highest priority
---(the newest of equals); the others stay paused where they were (their position is kept), and the switch crossfades.
---When the audible track is popped (sound.popMusic, or the entity script that pushed it goes away) the next one fades
---back in from where it paused; the base track (sound.music) is the bottom of the stack. The music still pauses with
---the pause menu and the editor's freeze, and the crossfades stand still then. One audible track at a time: there are
---no layered stems, no bar-synced transitions and no stingers.
---@param path string
---@param options? MusicPushOptions
---@return integer handle (0: nothing played)
function sound.pushMusic(path, options) end

---Takes a track off the stack (the base track too) with a crossfade to the one below, which resumes where it paused.
---A handle that is not in the stack does nothing. sound.stopMusic(handle) removes it without the fade.
---@param handle integer
---@param fade? number Seconds; defaults to the track's own fade
function sound.popMusic(handle, fade) end

---The handle of the audible track (0: none).
---@return integer
function sound.currentMusic() end

---@class MusicTrack
---@field handle integer
---@field priority integer
---@field base boolean The track of sound.music
---@field gain number 0 to 1: how far its crossfade is (1 is the audible track)
---@field playing boolean Its stream runs; a track held under another is paused
---@field leaving boolean Popped and fading out
---@field cursor number How far into its file it is, in PCM frames
---@field volume number Its own volume

---The music stack, bottom first, then the tracks fading out.
---@return MusicTrack[]
function sound.musicStack() end

---Whether music pauses together with the game's pause menu and resumes where it was. On by default; false lets music
---play through the pause menu (effects always pause). The editor's Pause always pauses music. The time scale never
---pauses or bends music.
---@param enabled boolean
function sound.setMusicPausesWithGame(enabled) end

---Whether music pauses together with the game (see setMusicPausesWithGame).
---@return boolean
function sound.musicPausesWithGame() end

---Enables or disables wall occlusion for spatial sounds globally (on by default). Off skips all occlusion raycasts.
---@param enabled boolean
function sound.setOcclusion(enabled) end

---Whether global audio occlusion is enabled.
---@return boolean
function sound.occlusion() end

---Sets which collision layers block spatial sounds (by default every layer). Only static and kinematic non-sensor
---bodies on these layers muffle sound.
---@param layers string[]
function sound.setOcclusionLayers(layers) end

---The collision layers currently used for audio occlusion.
---@return string[]
function sound.occlusionLayers() end

---The reverb sound effects go through now: the reverb zones around the listener, mixed and smoothed (wet 0 = none).
---@return {wet: number, roomSize: number, damping: number, width: number}
function sound.reverb() end

-- save ---------------------------------------------------------------------------------------------------------------

---Progress and settings that stay between runs. Values are numbers, strings, booleans or tables of those, nested.
---@class save
save = {}

---Sets a value (anything else is reported as an error and not saved).
---@param key string
---@param value number|string|boolean|table
function save.set(key, value) end

---A saved value, or `fallback` when there is none.
---@param key string
---@param fallback? any
---@return any
function save.get(key, fallback) end

---Whether a key has a value.
---@param key string
---@return boolean
function save.has(key) end

---Forgets a key.
---@param key string
function save.remove(key) end

---Writes the saved data to disk, and the save slot in use (noting the active scene in it); returns whether it worked.
---Both are also written when the game closes, if they changed.
---@return boolean
function save.write() end

---Picks save slot `slot` (1, 2, ...): one playthrough each, in its own file. A slot holds its own values
---(setSlotValue), the scene entities the game destroyed and the entities' state (Entity:setSavedState). Pick it before
---loading the level: with the game running the entities it says were destroyed leave the open scenes too, but those
---another slot destroyed do not come back. With autosave (setAutosave) the slot in use before is written first if it
---changed; without it, what it did not save is dropped. Until a slot is
---picked nothing is recorded: scenes load as their files have them. The save.set/get values belong to the whole game,
---not to slots.
---@param slot integer
---@return boolean
function save.useSlot(slot) end

---The save slot in use, or nil before useSlot.
---@return integer|nil
function save.slot() end

---@class SaveSlotInfo
---@field slot integer
---@field scene string the active scene when it was written
---@field savedAt number when it was written, in seconds since 1970 (UTC)
---@field playTime number seconds played in it

---The save slots that exist, by number: for a Continue or Load menu.
---@return SaveSlotInfo[]
function save.slots() end

---Deletes a save slot's file; deleting the one in use starts its progress over.
---@param slot integer
---@return boolean
function save.deleteSlot(slot) end

---Sets a value of the save slot in use (souls, the last bonfire, the player's place). nil forgets it.
---@param key string
---@param value number|string|boolean|table|nil
function save.setSlotValue(key, value) end

---A value of the save slot in use, or `fallback`.
---@param key string
---@param fallback? any
---@return any
function save.slotValue(key, fallback) end

---Forgets the destruction and state of the entities that respawn (Entity.respawns), as resting at a bonfire does.
---Load the scene again to bring them back: save.respawn(); engine.loadScene(...).
function save.respawn() end

---Autosave (on by default): the save slot writes itself about a second after something in it changes, and when the
---game closes, as in Dark Souls. Off: only save.write() saves the slot (at bonfires, checkpoints); quitting or
---switching slots drops what was not saved. An editor Play session never autosaves.
---@param enabled boolean
function save.setAutosave(enabled) end

---Whether the save slot saves itself (see setAutosave).
---@return boolean
function save.autosave() end

---Seconds played in the save slot (real time while the game runs, not paused).
---@return number
function save.playTime() end

-- settings -----------------------------------------------------------------------------------------------------------

---The player's options, each by name: masterVolume, musicVolume, effectsVolume (0 to 1), resolution (a choice of window
---sizes, "1920 x 1080"), renderScale (0.5 to 2), dynamicResolution, targetFps (a choice: 30, 60, 90, 120, 144; dynamic resolution's), msaa (a choice: 0, 2, 4, 8), fxaa, taa, fsr, fsrSharpness (0 to 2), ssao,
---ssaoQuality (a choice: "low", "medium", "high"), ssaoMethod (a choice: "ssao", "gtao"), volumetricFog (a choice: "off", "low", "medium", "high"),
---ssr, ssrQuality (a choice: "low", "medium", "high"), ssrHalfResolution, lodBias (0 to 4; how soon far models take simplified meshes), occlusionCulling, fullscreen
---and vsync. Choices from the list are set by value or by
---their text (`settings.set("msaa", "MSAA 4x")`). What `set` applies is kept in the save data (the "engine.*" keys), and
---the next run starts with it: it wins over project.json's defaults. The pause menu's document is built on these.
---@class settings
settings = {}

---Every setting's name.
---@return string[]
function settings.names() end

---Whether there is a setting of that name.
---@param name string
---@return boolean
function settings.has(name) end

---The current value: a number, a boolean, or for a choice its value (nil for a name that is not a setting).
---@param name string
---@return number|boolean|string|nil
function settings.get(name) end

---Applies a value and keeps it in the save data. A number is clamped and rounded to its step. False if the name is not a
---setting or the value does not fit.
---@param name string
---@param value number|boolean|string
---@return boolean
function settings.set(name, value) end

---One step up (1) or down (-1): a number by its step (it stops at the ends), a choice to the next (around the ends),
---a boolean flips. Kept in the save data like `set`.
---@param name string
---@param direction? integer Defaults to 1
---@return boolean
function settings.step(name, direction) end

---The texts of the choices of a list ("Off", "MSAA 2x"...), empty for a number or a boolean.
---@param name string
---@return string[]
function settings.choices(name) end

---What to show for the current value: "MSAA 4x", "1920 x 1080", "75%", "On".
---@param name string
---@return string
function settings.label(name) end

---Whether it matters now (FSR's sharpness while FSR is off or the scene is at full size, the window's size in
---fullscreen).
---@param name string
---@return boolean
function settings.enabled(name) end

---"number", "bool" or "choice".
---@param name string
---@return string
function settings.kind(name) end

---Min, max and step of a number (zeros for the others).
---@param name string
---@return number min
---@return number max
---@return number step
function settings.range(name) end

---Back to the game's default (project.json's, or the engine's) and out of the save data; with no name, all of them.
---@param name? string
function settings.reset(name) end

-- ui -----------------------------------------------------------------------------------------------------------------

---RmlUi documents (.rml), changed by element id.
---@class ui
ui = {}

---Loads and shows a document (the same one when loaded again); false if it cannot be loaded. Loaded by an entity script,
---the document is that entity's and closes with it (unless the game script or another entity also holds it).
---@param path string Relative to assets/
---@return boolean
function ui.load(path) end

---Closes a document ui.load opened (loading it again reads it anew); false if it was not open.
---@param path string The same path ui.load was given
---@return boolean
function ui.unload(path) end

---A data model's values, as a script holds them (what ui.model returns, and what reading a table in it gives). Reading a
---number, boolean or string gives it; reading a table gives another reference, so `hud.items[2].name` walks into the
---model. Writing a value changes the model and the documents that show it update at the next frame. `#` and `ipairs`
---work on arrays, `pairs` on records (over a copy), `table.insert` and `table.remove` on arrays; nil removes a record's
---field or an array's last element. A value is a number, boolean, string, a vec3 (the record x, y, z) or a table of
---them: a table with 1, 2, 3... is an array (an empty one too), one with names is a record. Using a reference after its
---model was removed is an error.
---@class UiModel
---@field [string|integer] any
local UiModel = {}

---Makes a data model for documents (RmlUi's data binding) and returns it. `values`' fields are the variables the
---documents can use (`{{ score }}`, `data-if="lives > 0"`, `data-class-hot="hot"`, `data-style-width="fill"`,
---`data-for="item : items"` with `{{ item.name }}`, `{{ items.size }}`); a field that is a function is an event, called
---by `data-event-click="buy(item.id, 'pear')"` with the arguments the document gives (numbers, booleans, strings). The
---names the documents use must be declared here, at the top level; below it a record's fields and an array's elements
---can come and go freely. A document says `<body data-model="hud">` for the model `"hud"`.
---
---MAKE THE MODEL BEFORE LOADING THE DOCUMENTS THAT USE IT: RmlUi binds a document to its model while it loads, so a
---document loaded first stays unbound (the engine warns in the log; ui.unload it and ui.load it again). Calling ui.model
---again for a name that exists (a game script that runs again after Stop) puts the new values and handlers in the same
---model, which the documents already bound to it keep using. Menus have their own models ("mainMenu", "pause_menu",
---"loading"): those names are taken (nil, with a warning).
---
---A model an entity script makes goes with the entity, after the documents it opened close; the game script's stays until
---ui.removeModel. A document that another script keeps open while the model is removed keeps what it shows and stops
---updating.
---@param name string
---@param values table
---@return UiModel|nil
function ui.model(name, values) end

---The model of that name that ui.model made, or nil.
---@param name string
---@return UiModel|nil
function ui.findModel(name) end

---Removes a model (the documents bound to it keep what they show and stop updating, so close them first); references
---to it stop working. False if there is no such model.
---@param name string
---@return boolean
function ui.removeModel(name) end

---Copies a model's values (or a table in it) as plain Lua tables and values, with no link to the model.
---@param value UiModel
---@return any
function ui.snapshot(value) end

---Loads a font file; documents use it by the family name inside the file (Inter, Keep Round and LatoLatin are there already).
---@param path string Relative to assets/
---@param fallback? boolean Also supplies glyphs the other fonts lack (symbols, other scripts). Defaults to false
---@return boolean ok False if the file could not be read
function ui.loadFont(path, fallback) end

---@class PauseMenuOptions
---@field enabled? boolean Escape opens it (default true)
---@field document? string The menu's document, relative to assets/. Default: the project's ui/pauseMenu.rml, else the engine's
---@field pause? boolean Opening pauses the game like F7 (default true); false: it keeps running under the menu
---@field freeCursor? boolean Opening frees the mouse and shows the cursor (default true)
---@field blockInput? boolean Keys and clicks do not reach the game while it is open (default true)
---@field escape? boolean Escape opens, steps back and closes it (default true); false: only code does

---The pause menu, as a Menu: `ui.pauseMenu():open("options")`, `ui.pauseMenu():isOpen()`, `ui.pauseMenu():close()`.
---Without an argument it only returns the Menu (opening works without Escape being enabled). With `true`/`false` it
---turns Escape on or off with the defaults, with a table it sets the options, and it returns the Menu as well.
---The document (assets/ui/pauseMenu.rml in a new project) is written against the data model "pause_menu":
---`settings.<name>`, `labels.<name>`, `enabled.<name>`, `screen`, and the events `set('name', value)`,
---`step('name', 1)`, `toggle('name')`, `show('screen')`, `back()`, `resume()`, `quit()` and `action('name')`.
---`action` calls the game script's `onMenuAction("pause", name)`, like any menu's, and the menu opening and closing
---call `onMenuOpened("pause")` and `onMenuClosed("pause")`. `open('ui/options.rml')` works in it too.
---@param options? boolean|PauseMenuOptions
---@return Menu
function ui.pauseMenu(options) end

---A menu: a document shown over the game (see ui.menu).
---@class Menu
local Menu = {}

---Opens it, on top of the menus that are open.
---@param screen? string The screen to start on, "main" by default
function Menu:open(screen) end

---Closes it, and everything opened over it; the menu below shows again.
function Menu:close() end

---@return boolean
function Menu:isOpen() end

---Goes to a screen of the document while it is open (the document's `show('screen')`; `back()` returns).
---@param screen string
function Menu:show(screen) end

---The menu's name: the document's file name without its extension, or the `name` option (what onMenuAction gets).
---@return string
function Menu:name() end

---@class MenuOptions
---@field name? string What onMenuAction(menu, name) calls it. Default: the file's name without .rml
---@field pause? boolean Opening pauses the game like F7 (default true); closing gives the pause back as it was
---@field freeCursor? boolean Opening frees the mouse and shows the cursor (default true)
---@field blockInput? boolean Keys and clicks do not reach the game while it is open (default true)
---@field escape? "none"|"back"|"close"|"quit"|boolean What Escape does on top: "close" (default, true) steps back from a
---screen and closes on the first; "back" only steps back; "quit" quits the game on the first screen; "none" (false) nothing

---Makes the menu for a document of the project, opens it and returns it. The document starts with
---`<body data-model="mainMenu">`, the file's name without .rml (two menus cannot share a document), and has `settings.<name>`, `labels.<name>`,
---`enabled.<name>`, `screen` and the events `set('name', value)`, `step('name', 1)`, `toggle('name')`,
---`show('screen')`, `back()`, `close()`, `quit()`, `open('ui/other.rml')` (another menu on top; `back()` returns) and
---`action('name')`, which calls `onMenuAction(menu, name)` in the game script. Only the menu opened last takes input.
---Calling it again with other options changes them. Elements are changed by id with ui.text and the rest, once it is opened.
---Opened by an entity script, the menu is closed when the entity goes (unless the game script or another entity also holds it).
---@param path string Relative to assets/
---@param options? MenuOptions
---@return Menu
function ui.menu(path, options) end

---@class LoadingScreenOptions
---@field document? string Relative to assets/. Default "ui/loading.rml"
---@field delay? number Seconds a load takes before the screen appears (default 0.2); a load over by then never shows it
---@field minimumTime? number Seconds it stays once shown (default 0.5)

---Shows a document while a scene loads (engine.loadScene) when that takes more than a moment. `true` takes the defaults,
---`false` turns it off. The document's data model "loading" has `progress` (0 to 1: the share of the scene's models read,
---so coarse for a scene with few) and `percent` (0 to 100).
---@param options? boolean|LoadingScreenOptions Defaults to true
function ui.loadingScreen(options) end

---Sets an element's content (the value goes through tostring).
---@param id string
---@param value any
function ui.text(id, value) end

---Shows or hides an element.
---@param id string
---@param visible boolean
function ui.show(id, visible) end

---Adds or removes a CSS class of an element.
---@param id string
---@param name string
---@param on boolean
function ui.class(id, name, on) end

---Sets one style property of an element ("color", "#ff0000"; "width", "50%"); "" goes back to the stylesheet's.
---@param id string
---@param property string
---@param value string
function ui.style(id, property, value) end

---Sets an attribute of an element ("src" of an image, "value" of an input).
---@param id string
---@param name string
---@param value string
function ui.attribute(id, name, value) end

---Calls a function when an element is clicked; false if there is no such element.
---@param id string
---@param handler fun()
---@return boolean
function ui.onClick(id, handler) end

---Clicks the first shown element that matches an RCSS selector (`"button.quit"`, `"#play"`,
---`"[data-event-click*=options]"`), as if the player had: its data-event-click runs. For driving menus from a script
---(a smoke test); false if nothing shown matches.
---@param selector string
---@return boolean
function ui.click(selector) end

---Whether an element that is shown (not hidden, nor in a hidden document) matches the RCSS selector.
---@param selector string
---@return boolean
function ui.isVisible(selector) end
