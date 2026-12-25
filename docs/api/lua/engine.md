<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# engine

### EngineCreateOptions

Options for engine.create. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `model` | `string` (optional) | "box", "sphere", "cylinder" or a model path relative to assets/ |
| `position` | `vec3` (optional) |  |
| `rotation` | `vec3` (optional) | Degrees |
| `scale` | `vec3` (optional) |  |
| `color` | `vec3` (optional) | Solid color |
| `emission` | `vec3` (optional) | Glow color |
| `glow` | `number` (optional) | Emission strength. Defaults to 1.5 |
| `body` | `"static"\|"dynamic"\|"kinematic"` (optional) | Gives it a physics body (any other string makes it dynamic) |
| `shape` | `"box"\|"sphere"\|"capsule"\|"convexHull"\|"mesh"` (optional) | The body's shape. Defaults to "box" |
| `mass` | `number` (optional) |  |
| `collision` | `boolean` (optional) | Adds collision from its model |
| `hitbox` | `HitboxOptions\|boolean` (optional) | Adds a swept weapon capsule hitbox (true fits it to the model) |
| `ragdoll` | `RagdollSettings\|boolean` (optional) | Adds the ragdoll settings (true: the defaults) |
| `hurtboxes` | `HurtboxesOptions\|boolean` (optional) | Lets weapons hit the bones of its animated model (true: as fitted to the mesh) |
| `springBones` | `SpringBonesOptions` (optional) | Adds spring bone chains and colliders to an animated model |
| `socket` | `SocketOptions` (optional) | Follows a bone of another entity's skeleton; `position`, `rotation` and `scale` are then relative to the bone |
| `script` | `string` (optional) | Script path relative to assets/ ("scripts/coin.lua") |
| `behavior` | `string` (optional) | Behavior tree that decides what it does, relative to assets/ ("ai/guard.behavior.json") |
| `tags` | `string[]` (optional) | Tags to give it, e.g. {"enemy"} |
| `layer` | `string` (optional) | Collision layer of its body, character and collision box: "default", "static", "player", "enemy", "projectile", "trigger", or one from physics.addLayer. Defaults to "default" |
| `character` | `CharacterOptions\|boolean` (optional) | A walking character (true for the defaults); it is its own physics body, so it replaces `body`. Its position is the capsule's middle |
| `agent` | `AgentOptions\|boolean` (optional) | A NavAgent (true for the defaults): it walks the navigation map where Entity.moveTo sends it, moving its `character` or, without one, its position (then at its feet) |
| `components` | `string[]` (optional) | Game components registered by C++ (Engine::registerComponent), by name, added with their default values: {"Player"}. A project with no C++ has none |

### JointOptions

Options for Entity:setJoint. Everything is optional; a key left out keeps its default. Angles are degrees, relative to the pose the joint was built in; a body that stalls a motor (a pillar in the way) stops it instead of being passed through.

| Field | Type | |
| --- | --- | --- |
| `type` | `"hinge"\|"fixed"\|"distance"\|"slider"\|"configurable"` (optional) | hinge: turns about `axis` (a door, a wheel); slider: moves along `axis` (a drawer, an elevator); fixed: welded in the current pose; distance: keeps two points apart; configurable: each of the six degrees of freedom locked, limited or free (a ball joint by default). Defaults to "hinge"; another string is an error |
| `target` | `string` (optional) | The Name of the entity it is joined to, which needs a physics body too. Empty (the default): the world. Nothing is built, with one warning, until it exists |
| `anchor` | `vec3` (optional) | The pivot (or the attach point of a distance joint) in the entity's own space, scaled by its scale. Defaults to its origin |
| `targetAnchor` | `vec3` (optional) | Distance only: the other end, in the target's own space (a world point when there is no target) |
| `axis` | `vec3` (optional) | The hinge axis or slider direction, in the entity's own space. Defaults to vec3(0, 1, 0) |
| `limits` | `boolean` (optional) | Hinge and slider: stop at `min` and `max`. Defaults to false |
| `min` | `number` (optional) | Limit: degrees for a hinge (-180 to 0), units for a slider (at most 0). Defaults to -90 |
| `max` | `number` (optional) | Limit: degrees for a hinge (0 to 180), units for a slider (at least 0). Defaults to 90 |
| `minDistance` | `number` (optional) | Distance: the closest the points get. Both distances 0 (the default): the distance they are at when built |
| `maxDistance` | `number` (optional) | Distance: the farthest they get (a rod: equal to minDistance; a rope: minDistance 0) |
| `motor` | `"off"\|"velocity"\|"position"` (optional) | Hinge and slider: off lets it move freely, velocity keeps `motorSpeed` up, position goes to `motorTarget` and holds it. Defaults to "off"; another string is an error |
| `motorSpeed` | `number` (optional) | Degrees per second (hinge) or units per second (slider) for the velocity motor |
| `motorTarget` | `number` (optional) | Degrees or units for the position motor |
| `maxMotorForce` | `number` (optional) | The most the motor pushes: N\*m for a hinge, N for a slider. Finite (the default is 100000) so a blocked motor stalls instead of exploding; it also caps a position motor's spring, so a heavy body that must hold a pose wants more |
| `springFrequency` | `number` (optional) | Hz. A position motor's stiffness (a door that swings back shut: motor "position", motorTarget 0, a low value like 2); for a distance joint it softens the limits into a rope or bungee. 0 (the default): a stiff 10 Hz motor, hard distance limits |
| `springDamping` | `number` (optional) | 0 (keeps oscillating) to 1 (settles without overshoot). Defaults to 1 |
| `collideConnected` | `boolean` (optional) | Whether the two joined bodies collide with each other. Defaults to false |
| `secondaryAxis` | `vec3` (optional) | Configurable: the frame's Y direction in the entity's own space (made perpendicular to `axis`, which is X). Defaults to vec3(1, 0, 0) |
| `linear` | `string[]` (optional) | Configurable: "locked", "limited" or "free" for moving along X, Y and Z of the frame. Defaults to {"locked", "locked", "locked"} |
| `angular` | `string[]` (optional) | Configurable: "locked", "limited" or "free" for turning about X (twist), Y and Z (swing). Defaults to {"free", "free", "free"} |
| `linearMin` | `vec3` (optional) | Configurable: the limits of a "limited" position axis, in units (at most 0). Defaults to vec3(-1, -1, -1) |
| `linearMax` | `vec3` (optional) | Configurable: at least 0. Defaults to vec3(1, 1, 1) |
| `angularMin` | `vec3` (optional) | Configurable: the limits of a "limited" rotation axis, in degrees (-180 to 0). Defaults to vec3(-45, -45, -45) |
| `angularMax` | `vec3` (optional) | Configurable: 0 to 180. Defaults to vec3(45, 45, 45) |
| `breakForce` | `number` (optional) | Any joint: past this force (N) in one physics step it breaks and the script hears onJointBroken. 0 (the default): never |
| `breakTorque` | `number` (optional) | Any joint: the same for torque (N\*m). 0 (the default): never |

### AgentOptions

Options for a NavAgent in engine.create. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `radius` | `number` (optional) | Defaults to 0.35 |
| `height` | `number` (optional) | Defaults to 1.8 |
| `maxSpeed` | `number` (optional) | Units per second. Defaults to 3.5 |
| `maxAcceleration` | `number` (optional) | Units per second, per second. Defaults to 10 |
| `stoppingDistance` | `number` (optional) | How close to the target counts as arrived. Defaults to 0.4 |
| `avoidance` | `"off"\|"low"\|"medium"\|"high"` (optional) | How carefully it steers around other agents (more costs more). Defaults to "medium" |
| `separation` | `number` (optional) | How hard other agents next to it push it away, 0 for none. Defaults to 1 |
| `faceMovement` | `boolean` (optional) | Turns toward where it goes. Defaults to true |
| `turnSpeed` | `number` (optional) | Degrees per second. Defaults to 360 |
| `useLinks` | `boolean` (optional) | Goes over NavLinks (Entity.setNavLink). Defaults to true |

### CharacterOptions

Options for a character in engine.create. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `radius` | `number` (optional) | Defaults to 0.35; times the larger of the entity's x and z scales |
| `height` | `number` (optional) | Total, round ends included. Defaults to 1.8; times the entity's y scale |
| `maxSlope` | `number` (optional) | Steepest slope it climbs, in degrees. Defaults to 50 |
| `stepHeight` | `number` (optional) | Highest step it climbs. Defaults to 0.35 |

Entities, scenes and the window.

### `engine.find(name)`

The entity with this name, or nil.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `Entity|nil`.

### `engine.findAll(name)`

Every entity with this name, by entity number.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `Entity[]`.

### `engine.run(fn)`

Runs a function as a coroutine that can `wait`; it lasts across scene loads (use self:run for one that should end with an entity). It starts at once, up to its first wait. Waits are game time, so they follow time.scale and stand still while paused. An error inside is reported on screen like any script error, and ends the coroutine.

```lua
engine.run(function()
 ui.text("message", "Get ready")
 wait(2)
 ui.text("message", "Go!")
end)
```

| Argument | Type | |
| --- | --- | --- |
| `fn` | `fun()` |  |

Returns `integer` handle For engine.stop.

### `engine.stop(handle)`

Stops a coroutine started with engine.run or self:run (nothing for one that already ended).

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |

### `wait(seconds)`

Suspends the coroutine it is called in for that many seconds of game time; wait() until the next frame. Only inside engine.run / self:run (anywhere in the functions they call): elsewhere it is an error.

| Argument | Type | |
| --- | --- | --- |
| `seconds` | `number` (optional) |  |

### `engine.findTagged(tag)`

Every entity with this tag (self:addTag("enemy"), or tags = {"enemy"} in engine.create), by entity number.

| Argument | Type | |
| --- | --- | --- |
| `tag` | `string` |  |

Returns `Entity[]`.

### `engine.findWithComponent(component)`

Every entity with a component, by entity number ("Model", "Script", or a game component registered in C++).

| Argument | Type | |
| --- | --- | --- |
| `component` | `string` |  |

Returns `Entity[]`.

### `engine.spawn(prefab, position, rotation)`

Puts a copy of a prefab in the scene (its root at `position`, turned `rotation`).

| Argument | Type | |
| --- | --- | --- |
| `prefab` | `string` | Path relative to assets/ |
| `position` | `vec3` (optional) |  |
| `rotation` | `vec3` (optional) | Degrees |

Returns `Entity|nil`.

### `engine.create(name, options)`

Creates an entity.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `options` | `EngineCreateOptions` (optional) |  |

Returns `Entity|nil`.

### `engine.destroy(entity)`

Destroys an entity (nothing for nil or one already destroyed).

| Argument | Type | |
| --- | --- | --- |
| `entity` | `Entity\|nil` |  |

### `engine.loadScene(path)`

Loads a scene file, replacing the current place (the active scene, its areas, and runtime entities). The Game layer (loaded with engine.loadGameLayer or project.json's "game") survives the switch.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

### `engine.loadGameLayer(path)`

Loads the Game layer file (player, camera, HUD, managers) into the dedicated Game slot. Entities in the Game layer survive engine.loadScene and are reset on editor Stop like everything else. Passing "" unloads the Game layer. Returns false if the file could not be read.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

Returns `boolean`.

### `engine.unloadGameLayer()`

Unloads the Game layer and destroys its entities.

### `engine.gameLayerPath()`

The loaded Game layer file path, or "" if none is loaded.

Returns `string`.

### `engine.activeScene()`

The active scene's file (the last one loaded with loadScene, until engine.setActiveScene picks another), "" before one was.

Returns `string`.

### `engine.loadSceneAdditive(path)`

Opens one more scene file next to the ones that are open, keeping their entities (several scenes at once, each entity in one of them). Like engine.loadScene it reads the models first (engine.isLoadingScene is true meanwhile) and makes the entities at the end of a frame; asking for a file that is already open does nothing. The active scene and the Adds a scene file as a `script` area of the active scene (owned per ScriptOwnership: when called from an entity's script, it unloads when that entity is destroyed). The active scene and active camera stay as they are (a camera the file marks active takes the view only if there was none), and the file's collision layers are added to the ones in effect. Only the active scene's Environment (Skybox and directional lights) counts; Skybox and directional lights in a non-active additive scene are ignored until it becomes the active scene. Entities of different scenes find each other by name (engine.find): a parent or a prefab link never crosses scenes, and parenting an entity under one of another scene moves it (and what is below it) into that scene.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

### `engine.unloadScene(path)`

Removes an open scene: its entities (and their children) are destroyed at the end of the frame, and its collision layers go. The only open scene is never unloaded (engine.loadScene replaces it). If it was the active scene, the first one still open becomes it; if it held the active camera, the first camera of the others takes the view.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | The file as it was opened |

Returns `boolean` ok false when no such scene is open, or it is the only one.

### `engine.loadedScenes()`

The open scenes' files, in the order they were opened.

Returns `string[]`.

### `engine.setActiveScene(path)`

Makes an open scene the active one.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | The file as it was opened |

Returns `boolean` ok false when that file is not open.

### `engine.isLoadingScene()`

Whether a loadScene or loadSceneAdditive is still waiting for its models (the old scenes keep running until they are ready).

Returns `boolean`.

### `engine.isTeleporting()`

Whether a teleport (Entity:teleport) waits for the areas at its destination (the game is held meanwhile).

Returns `boolean`.

### `engine.sceneLoadProgress()`

How far a loadScene is, from 0 to 1: the share of the scene's models that are read (1 when none is loading). The scene's entities are made in the last frame, in one step, and textures upload as they are first drawn: neither is counted.

Returns `number`.

### `engine.preload(path)`

Reads a model on a worker thread, so creating it later (engine.create, engine.spawn) does not stall a frame.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

### DecalOptions

What engine.addDecal sticks on.

| Field | Type | |
| --- | --- | --- |
| `position` | `vec3` | On the surface |
| `normal` | `vec3` (optional) | Of the surface there. Defaults to vec3(0, 1, 0) |
| `texture` | `string` (optional) | Relative to assets/, transparent at its borders; without one, just the color |
| `normalMap` | `string` (optional) | Relative to assets/ |
| `color` | `vec3` (optional) | Times the texture |
| `opacity` | `number` (optional) | 0 to 1 (the default) |
| `size` | `number` (optional) | World units across. Defaults to 1 |
| `width` | `number` (optional) | In place of size, across |
| `height` | `number` (optional) | In place of size, from its bottom to its top |
| `depth` | `number` (optional) | How far in and out of the surface it reaches, for what is not flat. Defaults to half its size |
| `rotation` | `number` (optional) | Degrees around the normal; any without it. At 0 its top is up on a wall |
| `maxAngle` | `number` (optional) | Degrees that what it wraps around can be turned away. Defaults to 70 |
| `blend` | `"lit"\|"multiply"` (optional) | "lit" (the default) covers the surface; "multiply" darkens it, keeping its look |
| `roughness` | `number` (optional) | Defaults to 0.9 |
| `metallic` | `number` (optional) | Defaults to 0 |
| `life` | `number` (optional) | Seconds it lasts; 0 (the default) until it makes room for another |
| `fade` | `number` (optional) | Seconds of its life it takes to fade out. Defaults to 1 |
| `entity` | `Entity` (optional) | Only on this one |

### `engine.addDecal(options)`

Sticks a picture on the surfaces around a place: a bullet hole, blood, soot. It goes along with what it is on, and away with it; on an animated model it bends with the bones, from the pose it was stuck on in. All go when the scene is replaced.

| Argument | Type | |
| --- | --- | --- |
| `options` | `DecalOptions` |  |

Returns `integer|nil` id For engine.removeDecal; nil when there is no surface there.

### `engine.removeDecal(id)`

Takes off a decal that engine.addDecal stuck on; false if it was gone.

| Argument | Type | |
| --- | --- | --- |
| `id` | `integer` |  |

Returns `boolean`.

### `engine.clearDecals()`

Takes off every decal that engine.addDecal stuck on.

### `engine.decalCount()`

How many decals engine.addDecal stuck on are there.

Returns `integer`.

### `engine.setMaxDecals(count)`

How many there can be before the oldest goes: 256 by default, 1024 at most; 0 turns them off.

| Argument | Type | |
| --- | --- | --- |
| `count` | `integer` |  |

### `engine.developerTools()`

Whether the developer's tools are on: the editor (F2), the debug keys and the command line options. Off in a game exported for players (the launcher's Export), so a game can leave its own cheats and debug drawing out there too.

Returns `boolean`.

### `engine.maxDecals()`

How many decals there can be.

Returns `integer`.

### `engine.screenshot(path, delay, quitAfter)`

Saves a BMP of the next frame.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |
| `delay` | `number` (optional) | Seconds to wait after start-up first. Defaults to 0 |
| `quitAfter` | `boolean` (optional) | Closes the game afterwards. Defaults to false |

### `engine.screenRay(x, y)`

The ray from the active camera through a point of the window, for picking. Takes window coordinates, so `engine.screenRay(input.mouse())` works as it is.

| Argument | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `y` | `number` |  |

Returns `vec3|nil` origin, `vec3|nil` direction Unit length; nil with both when there is no active camera.

### `engine.pick(x, y)`

The nearest visible model under a point of the window (triangle accurate, unlike physics bodies): `local hit = engine.pick(input.mouse())`.

| Argument | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `y` | `number` |  |

Returns `RaycastHit|nil`.

### `engine.setTitle(title)`

Sets the window's title.

| Argument | Type | |
| --- | --- | --- |
| `title` | `string` |  |

### `engine.setWindowSize(width, height)`

Resizes the window, in window units (points on a Retina screen, pixels elsewhere; not framebuffer pixels). Does nothing for a size that is not positive. In fullscreen it is the size the window takes when it leaves it.

| Argument | Type | |
| --- | --- | --- |
| `width` | `integer` |  |
| `height` | `integer` |  |

### `engine.windowSize()`

The window's size in window units, after the system applied the last setWindowSize.

Returns `integer` width, `integer` height.

### `engine.resolutions()`

Window sizes that fit the display the window is on (usable area, without taskbar or menu bar, and room for the window's title bar), smallest first: the common 16:9 sizes (the display's own size is what fullscreen is for). On a display smaller than all of them, the window's current size. Never empty.

Returns `{ width: integer, height: integer }[]`.

### `engine.setRenderScale(scale)`

The 3D scene is drawn at the framebuffer's pixels times this scale. Below 1 is faster: the picture is stretched onto the window linearly, by FSR 1 when it is on and TAA is off, or rebuilt at the window's size by TAAU when TAA is on. Above 1 is sharper (supersampling). Clamped to 0.5 to 2; 1 by default. The editor and the game UI keep drawing at the framebuffer's own size.

| Argument | Type | |
| --- | --- | --- |
| `scale` | `number` |  |

### `engine.renderScale()`

The render scale (0.5 to 2).

Returns `number`.

### `engine.setDynamicResolution(options)`

Dynamic resolution, off by default: while on, the scene is drawn below the render scale (never above it) when the GPU cannot keep up with `targetFps` (20 to 240, 60 by default), down to `minScale` (0.5 to 1, 0.6 by default), and goes back up when there is room. Pass true or false, or a table: only the fields given change.

| Argument | Type | |
| --- | --- | --- |
| `options` | `boolean\|{ enabled?: boolean, targetFps?: number, minScale?: number }` |  |

### `engine.dynamicResolution()`

The dynamic resolution settings in use.

Returns `{ enabled: boolean, targetFps: number, minScale: number }`.

### `engine.currentRenderScale()`

The render scale the scene is drawn at now: `engine.renderScale()`, or below it while dynamic resolution lowers it.

Returns `number`.

### engine.ProfileEntry

```
timer queries or the result is not in yet (it comes a few frames late)
```

| Field | Type | |
| --- | --- | --- |
| `name` | `string` | the stage ("physics", "opaque") |
| `path` | `string` | names from the top of the tree: "frame/update/physics" |
| `depth` | `integer` | 0 for the top; deeper rows are inside the row above them with a lower depth |
| `cpuMs` | `number` | CPU milliseconds, a moving average over the recent frames |
| `cpuMax` | `number` | the worst of the last 120 frames |
| `gpuMs` | `number\|nil` | GPU milliseconds for render passes; nil elsewhere, and where the driver has no |
| `gpuMax` | `number\|nil` |  |

### `engine.setProfiling(on, gpu)`

Turns the frame profiler on or off. Off by default (then a stage costs almost nothing); it also records while the editor's Profiler panel (`showProfiler`) or the performance overlay (`showStats`, F5) is up. `gpu = false` times the CPU only: the GPU's times cost some of their own (on macOS close to 0.1 ms a pass), so measure the CPU side without them.

| Argument | Type | |
| --- | --- | --- |
| `on` | `boolean` |  |
| `gpu` | `boolean` (optional) | true by default |

### `engine.profiling()`

Whether `engine.setProfiling(true)` is in effect (not whether the panel or the overlay turned it on).

Returns `boolean`.

### `engine.profile()`

Where the frame's time went, as a list of rows in the order of a tree (see `depth`): "frame" holds "update" (input, physics, scripts...) and "render" (shadows, ssao, opaque, sky, transparent, post, game ui...) and "swap", the wait for the buffer swap. Empty until a frame was recorded, so turn it on a frame or two before reading.

Returns `engine.ProfileEntry[]`.

### `engine.renderResolution()`

The scene's size in pixels now: the framebuffer's size (the window's, times its pixel density) times the render scale.

Returns `integer` width, `integer` height.

### `engine.setMsaa(samples)`

Multisample antialiasing of the 3D scene: 0 (off), 2, 4 or 8 samples per pixel. Other numbers snap down to one of these (1 and below mean off). A GPU without that count gives the next one up it has, or its most: every GPU has 4, a few have no 2. 2 by default. Changing it remakes the scene targets; `engine.renderResolution()` and shadow maps are not affected. While it is on, the edges of cut-out surfaces (alpha-mask materials, custom shaders that call `cutBelow`) are smoothed too.

| Argument | Type | |
| --- | --- | --- |
| `samples` | `integer` |  |

### `engine.msaa()`

The MSAA sample count in use: 0 (off), 2, 4 or 8 (what the GPU allows).

Returns `integer`.

### `engine.setFxaa(enabled)`

FXAA 3.11 on the tone mapped image, before the upscale and the final composite. Off by default.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.fxaa()`

Whether FXAA is on.

Returns `boolean`.

### `engine.setTaa(enabled)`

Turns temporal antialiasing on or off; off by default. It smooths over several frames, so it also calms what shimmers (thin things, bright specks), which MSAA does not, at the cost of a little sharpness. When the render scale (or dynamic resolution) is below 1, TAA automatically upscales to display resolution (TAAU) in place of FSR 1 and keeps its history across scale changes. Works with or without MSAA and FXAA.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.taa()`

Whether temporal antialiasing is on.

Returns `boolean`.

### `engine.setTaaSharpness(amount)`

How much the picture is sharpened while TAA (or TAAU) is on, 0 (not at all) to 1, clamped; 0.5 by default.

| Argument | Type | |
| --- | --- | --- |
| `amount` | `number` |  |

### `engine.taaSharpness()`

TAA's sharpness (0 to 1).

Returns `number`.

### `engine.setFsr(enabled)`

AMD FidelityFX Super Resolution 1 (EASU upscale, RCAS sharpening) in place of the linear stretch while the render scale is below 1 and TAA is off; at 1 or above, or whenever TAA is on (which uses TAAU instead), it does nothing. Off by default.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.fsr()`

Whether FSR is turned on (it only upscales while the render scale is below 1).

Returns `boolean`.

### `engine.setFsrSharpness(stops)`

FSR's RCAS sharpening in stops of attenuation, 0 (sharpest) to 2 (mildest), clamped. 0.2 by default.

| Argument | Type | |
| --- | --- | --- |
| `stops` | `number` |  |

### `engine.fsrSharpness()`

FSR's sharpness (0 to 2).

Returns `number`.

### `engine.setLodBias(bias)`

Sets the level-of-detail bias. Models far enough that a simplified version of their mesh differs from the original by under about a pixel times the bias are drawn with it (meshes of 1000 triangles or more get up to three, made when they load). 1 by default; above 1 takes coarser versions sooner (faster, less exact), below 1 later, 0 turns them off. Clamped to 0 to 8. The player's choice in the options overrides it.

| Argument | Type | |
| --- | --- | --- |
| `bias` | `number` |  |

### `engine.lodBias()`

The level-of-detail bias (0 to 8).

Returns `number`.

### `engine.terrainHeight(x, z)`

The height of the ground (a terrain) at a place, or nil where there is none.

| Argument | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `z` | `number` |  |

Returns `number?`.

### `engine.terrainLayer(x, z)`

The layer the ground is painted with at a place, 1 to 4, or nil where there is none: for footsteps, say.

| Argument | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `z` | `number` |  |

Returns `integer?`.

### `engine.setImpostors(enabled)`

Turns impostors on or off. On by default: detailed models that are far away are drawn as flat pictures of themselves, which cost next to nothing. Off draws their meshes (to compare).

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.impostors()`

Whether impostors are on.

Returns `boolean`.

### `engine.setOcclusionCulling(enabled)`

Turns occlusion culling on or off. On by default: models completely hidden behind large opaque ones (walls, floors, big props) are not drawn by the camera's passes, which saves the most in interiors; shadows are not affected and the picture stays the same. Off draws everything the camera could see (to compare). The player's choice in the options overrides it.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.occlusionCulling()`

Whether occlusion culling is on.

Returns `boolean`.

### `engine.setSsao(enabled)`

Turns ambient occlusion (SSAO) on or off. It darkens the ambient light in creases and where objects meet the floor (never direct lights or emission); on by default. The player's choice in the pause menu overrides a project's `"graphics"` setting.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.ssao()`

Whether ambient occlusion is on.

Returns `boolean`.

### SsaoOptions

Ambient occlusion settings. Every field is optional: only those given change.

| Field | Type | |
| --- | --- | --- |
| `radius` | `number` (optional) | How far from a point geometry can shade it, in world units (0.05 to 10, default 0.5) |
| `intensity` | `number` (optional) | The AO's power (0 to 4, default 1; 0 turns it off) |
| `quality` | `"low"\|"medium"\|"high"` (optional) | Samples per pixel: 8, 16 or 32 (default "medium") |
| `method` | `"ssao"\|"gtao"` (optional) | How it is computed: GTAO is closer to how light really gets into corners, with no dark halos (default "ssao") |
| `halfResolution` | `boolean` (optional) | Computed at half the render size, about 4x cheaper (default true) |

### `engine.setSsaoSettings(options)`

Changes the ambient occlusion settings, clamped to their limits. The scene's Skybox keeps radius and intensity, so a level can carry its own (they are saved with the scene).

| Argument | Type | |
| --- | --- | --- |
| `options` | `SsaoOptions` |  |

### `engine.ssaoSettings()`

The ambient occlusion settings, all fields.

Returns `SsaoOptions`.

### `engine.setSsr(enabled)`

Sets the player permission flag for screen-space reflections (SSR); on by default. SSR runs only when the scene's Skybox also enables it (a scene without a Skybox has no SSR). Never modifies the scene's Skybox.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.ssr()`

Whether the player setting permits screen-space reflections (default true).

Returns `boolean`.

### `engine.ssrActive()`

Whether screen-space reflections are effectively active for the current scene (player flag AND scene Skybox).

Returns `boolean`.

### SsrOptions

Screen-space reflection settings. Every field is optional: only those given change.

| Field | Type | |
| --- | --- | --- |
| `quality` | `"low"\|"medium"\|"high"` (optional) | Ray march steps: 16, 32 or 64 plus 5 refinement steps (default "medium"). The player's, the same in every scene |
| `maxDistance` | `number` (optional) | World units a reflection ray travels (1 to 200, default 30) |
| `thickness` | `number` (optional) | How thick depth buffer surfaces are treated as, in world units (0.01 to 5, default 0.3) |
| `maxRoughness` | `number` (optional) | Rougher surfaces receive no SSR; faded from 0.6 of this down to 0 at it (0 to 1, default 0.5) |
| `intensity` | `number` (optional) | How much SSR replaces the probes where a hit is found (0 to 1, default 1) |
| `halfResolution` | `boolean` (optional) | Traced at half the render size then upsampled with a depth-aware filter (default true). The player's too |

### `engine.setSsrSettings(options)`

Changes the screen-space reflection settings, clamped to their limits. All but `quality` and `halfResolution` are the scene's, saved in its Skybox when there is one.

| Argument | Type | |
| --- | --- | --- |
| `options` | `SsrOptions` |  |

### `engine.ssrSettings()`

The screen-space reflection settings, all fields.

Returns `SsrOptions`.

### `engine.setFullscreen(enabled)`

Borderless fullscreen at the desktop's size; the window comes back at its old size when it is turned off.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `engine.isFullscreen()`

Whether the window is fullscreen.

Returns `boolean`.

### engine.Toggle

- `"freeCamera"`: the player flies the camera (WASD + mouse) instead of the game; off by default
- `"freeCameraVertical"`: the free camera also moves up and down (Space / Q); on by default
- `"cursorLock"`: the mouse is held by the window, for looking around
- `"wireframe"`
- `"showUI"`: the editor (F2)
- `"shadows"`
- `"showStats"`: the performance overlay (F5)
- `"vsync"`
- `"paused"`: the simulation stops; the camera and UI keep going
- `"gammaCorrect"`
- `"uiDebugger"`: the game UI debugger (F9)
- `"bloom"`
- `"showProfiler"`: the editor's Profiler panel (it records while it is open; needs showUI)

### `engine.setToggle(name, on)`

Turns one of the engine's switches on or off, the same ones the F keys and the editor's Settings change. An unknown name is an error that lists the known ones.

| Argument | Type | |
| --- | --- | --- |
| `name` | `engine.Toggle` |  |
| `on` | `boolean` |  |

### `engine.isToggled(name)`

Whether one of the engine's switches is on.

| Argument | Type | |
| --- | --- | --- |
| `name` | `engine.Toggle` |  |

Returns `boolean`.

### `engine.quit()`

Closes the game at the end of this frame.

### `engine.setSkyColor(color)`

Sets the color behind everything (the skybox panorama, if there is one, draws over it). It is kept in the scene file (on the first Skybox component, which this adds when there is none) and shows in the editor.

| Argument | Type | |
| --- | --- | --- |
| `color` | `vec3` | 0-1 per channel; black until set |

### `engine.skyColor()`

The sky color.

Returns `vec3`.

### FogOptions

Settings for engine.setFog. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `enabled` | `boolean` (optional) | Defaults to true when a table is given |
| `color` | `vec3` (optional) | The fog color; without one the fog takes the sky color (engine.setSkyColor), so distant things fade into the sky |
| `matchSky` | `boolean` (optional) | Take the sky color (the default until a `color` is given) |
| `mode` | `"linear"\|"exponential"` (optional) | "linear" is clear up to `start` and solid from `finish`; "exponential" thickens smoothly with `density` |
| `start` | `number` (optional) | Linear: distance from the camera where it begins. Defaults to 10 |
| `finish` | `number` (optional) | Linear: distance where it is solid. Defaults to 100 |
| `density` | `number` (optional) | Exponential: per world unit, about 0.02 is gentle. Defaults to 0.02 |

### `engine.setFog(settings)`

Fog for the scene, kept in the scene file with the sky and shown in the editor's Skybox panel. Lit things blend toward the fog color with distance; particles fade out. Only the fields given change; `false` turns it off.

| Argument | Type | |
| --- | --- | --- |
| `settings` | `FogOptions\|false` |  |

### `engine.fog()`

The fog's settings. `color` is the sky color while `matchSky` is true.

Returns `FogOptions`.

### VolumetricFogOptions

Settings for engine.setVolumetricFog. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `enabled` | `boolean` (optional) | Defaults to true when a table is given |
| `color` | `vec3` (optional) | How much of each color of the light it scatters. Defaults to white |
| `density` | `number` (optional) | Per world unit: the default, 0.02, hides most of what is 100 away |
| `height` | `number` (optional) | In the world: up to here it is as dense as that, and above it thins out. Defaults to 0 |
| `falloff` | `number` (optional) | How fast it thins out above that, per unit; 0 is the same everywhere. Defaults to 0.1 |
| `anisotropy` | `number` (optional) | How much brighter it is looking toward the light: 0 the same from everywhere, up to 0.95. Defaults to 0.5 |
| `distance` | `number` (optional) | How far from the camera it is drawn. Defaults to 120 |
| `ambient` | `number` (optional) | How much of the scene's ambient light it takes. Defaults to 1 |

### `engine.setVolumetricFog(settings)`

Fog that the lights show in: shafts of sunlight, cones around lamps, with their shadows. Another thing than engine.setFog, which only fades what is far into a color and costs nothing. Kept in the scene file with the sky. Only the fields given change; `false` turns it off.

| Argument | Type | |
| --- | --- | --- |
| `settings` | `VolumetricFogOptions\|false` |  |

### `engine.volumetricFog()`

The volumetric fog's settings.

Returns `VolumetricFogOptions`.

### `engine.setVolumetricFogQuality(quality)`

How finely volumetric fog is drawn, in scenes that have it; "medium" by default. This is the player's, for speed.

| Argument | Type | |
| --- | --- | --- |
| `quality` | `"off"\|"low"\|"medium"\|"high"` |  |

### `engine.volumetricFogQuality()`

How finely volumetric fog is drawn.

Returns `"off"|"low"|"medium"|"high"`.

### `engine.setAmbient(color, intensity)`

Light added to everything lit, from nowhere: color times intensity (an intensity of 0 adds nothing, which is how scenes start). Lights have no ambient of their own; this and the sky's lighting are the fill. Kept in the scene file with the sky.

| Argument | Type | |
| --- | --- | --- |
| `color` | `vec3` | 0-1 per channel |
| `intensity` | `number` (optional) | Defaults to 1 |

### `engine.ambient()`

The scene's ambient light.

Returns `vec3` color, `number` intensity.

### `engine.setEnvironmentIntensity(intensity)`

How strongly the sky lights the scene: objects get diffuse light and reflections from the skybox panorama (or evenly from the sky color when there is no image, so a black sky adds nothing). 1 by default; 0 turns it off. Kept in the scene file with the sky.

| Argument | Type | |
| --- | --- | --- |
| `intensity` | `number` |  |

### `engine.environmentIntensity()`

The sky's lighting intensity.

Returns `number`.

### `engine.bakeCubemaps()`

Captures every cubemap of the open scenes and writes each one's file (assets/probes/&lt;scene file name>/&lt;entity name>.probe), setting its bakedPath; saving the scene then keeps the paths. Returns how many were baked. Writes nothing (returns 0) while the editor is testing. See also Entity:refreshCubemap.

Returns `integer`.

### `engine.cubemapCount()`

How many cubemaps are lighting the scene now (those with data that are not hidden).

Returns `integer`.

### `engine.cubemapCaptures()`

How many cubemap captures were made since the game started (when scenes load, and refresh and bake calls).

Returns `integer`.

### `engine.bakeLighting()`

Bakes the lighting of the open scenes: their lightmaps and light probe volumes (the "Lightmap" and "LightProbeVolume" components, made in the editor) get the light that the static models receive and bounce from the "mixed" and "baked" lights and the sky, and their files are written. Takes seconds to minutes: a tool, not something to call in play. Returns how many lightmaps and volumes it baked; 0 while the editor is testing.

Returns `integer`.

### `engine.clearLighting()`

Forgets the baked lighting of the open scenes. Returns how many lightmaps and volumes had one.

Returns `integer`.

### `engine.isLightingStale(volume)`

Whether a static model, a mixed or baked light, the sky or the lightmap or light probe volume itself changed since it was baked.

| Argument | Type | |
| --- | --- | --- |
| `volume` | `Entity` | The one with the Lightmap or LightProbeVolume |

Returns `boolean`.

### `engine.sceneBounds(path)`

The box that holds the models of an open scene, in the world: what to put in a world file's "bounds" (see `streaming`). nil when the scene is not open or has no model.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | The file as it was opened |

Returns `{ min: vec3, max: vec3 }|nil`.
