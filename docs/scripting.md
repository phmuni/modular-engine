# Scripting in Lua

What scripts can do, coroutines, tweens, tags. Part of the [documentation](README.md).

- [Lua scripts](#lua-scripts)
- [Tweens and coroutines](#tweens-and-coroutines)
- [Tags](#tags)

## Lua scripts

An entity's `Script` component names a Lua file (`scripts/coin.lua`, relative to `assets/`) that gives it its behavior.
A game script (`scripts().runGameScript(...)`, or `project.json`'s `script`) runs for the whole game; the shared `game`
table is seen by every script. Saved scripts reload while the game runs, keeping each entity's state, and errors show
on screen with their file and line without stopping the game. A value of the wrong type is such an error, also where it
could have been left out: `camera.shake(1, "long")`, or `mass = "heavy"` in the options of `engine.create`.

```lua
-- scripts/coin.lua
properties = {                               -- tunable values, see below
  spin = 120,
}
function onStart(self)                       -- once; fields on self are this entity's own state
  self.score = 0
end
function onUpdate(self, dt)                  -- every frame
  local rotation = self.rotation
  rotation.y = rotation.y + self.spin * dt
  self.rotation = rotation
end
function onOverlap(self, other)              -- its Collision box overlaps another; also onContact(self, other, point,
  if other.name == "Player" then             --   normal) and onContactEnd(self, other) for physics bodies, and onReload(self) after an edit
    game.score = game.score + 1
    sound.play("sounds/coin.wav")
    self:destroy()
  end
end
```

A script's `properties` table lists the values worth tuning: numbers, booleans, strings and `vec3`s (a name with
"color" in it gets a color picker). They show in the editor's Properties panel under the entity's Script, with the
script's value as the default, and each entity can override them there (a `reset` button returns one to the default).
Before `onStart` every property is a field of `self` (`self.spin`), with the entity's value if it has one. Editing one
while the game runs updates `self` at once, and so does saving the script with a new default. Overrides are saved in
scene files as `"Script": {"path": "scripts/coin.lua", "properties": {"spin": 200}}`. A property the script stops
declaring disappears from the panel, but its override stays in the file in case the script declares it again. The panel
lists them by name, and reads the file (running its top level once) even while the game is not running.

What scripts can use:

| | |
| --- | --- |
| `vec3(x, y, z)` | `+ - * /`, `:length()`, `:normalized()`, `:dot(v)`, `:cross(v)`, `:distance(v)`, `:lerp(v, t)` |
| Entities (`self`, `other`) | `name`, `position`, `rotation`, `scale`, `forward`, `right`, `transform`, `light`, `particles`, `valid`, `visible`, `:destroy()`, `:has("RigidBody")` (or a game component's name), `:parent()`, `:setParent(e)`, `:children()`, `:setColor(c)`, `:setEmission(c, strength)`, `:setVisible(b, part)`, `:isVisible(part)`, `:attachTo(e, bone, opts)`, `:detach()`, `:attachedBone()`, `:bones()`, `:setHitbox(opts)`, `:sweep(active)`, `:setTexture(slot, path)`, `:setMetallic(n)`, `:setRoughness(n)`; bodies: `velocity`, `:impulse(v)`, `:force(v)`; characters: `:move(v)`, `:jump(speed)`, `onGround`; agents: `:moveTo(p)`, `:stopMoving()`, `:agentState()`, `:agentVelocity()`, `:setAgentSpeed(s)`, `:canSee(e, opts)`, `:distanceTo(e)`; `layer` (collision layer, by name); `:play(clip, fade, loop)`, `:clips()`, `:sound(path, volume, pitch)`; particles: `:addParticles()`, `:removeParticles()`, `:burst(count)`, `:clearParticles()` and the emitter's fields in `particles` (see [Particles from scripts](#particles-from-scripts)); tags: `:addTag(t)`, `:removeTag(t)`, `:hasTag(t)`, `:tags()`; its `AudioSource`: `:playAudio()`, `:stopAudio()`, `:pauseAudio()`, `audioPlaying`, `audioVolume`, `audioPitch`, `audioLoop`; `:color()`; `:run(fn)` (a coroutine that ends with the entity); any other field is the entity's own (`other.health`) |
| `engine` | `setProfiling(on, gpu)`, `profiling()`, `profile()` (see [Profiling](development.md#profiling)), `find(name)`, `findAll(name)`, `findTagged(tag)`, `findWithComponent(name)`, `create(name, { model, position, rotation, scale, color, emission, body, shape, mass, collision, script, tags, layer, character, agent, components })`, `spawn(prefab, position, rotation)`, `destroy(e)`, `loadScene(path)`, `setTitle(text)`, `quit()`, `setSkyColor(c)`, `skyColor()`, `setFog({...})`, `fog()`, `setAmbient(c, intensity)`, `ambient()`, `run(fn)` and `stop(handle)` (coroutines) |
| `wait(seconds)` | inside `engine.run` / `self:run`: suspends the coroutine for game time; `wait()` until the next frame |
| `tween` | `to(entity, "position" \| "rotation" \| "scale" \| "color" \| "emission" \| "intensity", value, seconds, easing, onComplete)`, `value(from, to, seconds, easing, fn, onComplete)`, `cancel(handle)`; easings `linear`, and `easeIn`, `easeOut` and `easeInOut` followed by `Quad`, `Cubic`, `Sine`, `Back`, `Elastic` or `Bounce` (`easeOutBack`, `easeInOutElastic`...) |
| `input` | `axis(name)`, `down(name)`, `pressed(name)`, `released(name)` (the actions and axes of `input.json`), `key("Space")`, `keyPressed("Space")`, `simulateKey(name, down)`, `simulateMouseMove(x, y)`, `simulateMouseButton(button, down)`, `simulateGamepad(name, value)` (tests and automation), `device()` (what the player used last), `mouse()`, `mouseDown(button)`, `wheel()`, `click(button)`, `bindings(path)`; `mouseDelta()`, `captureMouse(b)`, `isMouseCaptured()`, `showCursor(b)`; text entry: `startText(initial, maxLength)`, `text()`, `typed()`, `stopText()`; `rumble(low, high, seconds)`, `stopRumble()` |
| `camera` | `lookAt(from, target, up)` (`up` rolls the view), `up()`, `position()`, `forward()`, `fov()`, `setFov(degrees)`, `follow(entity, { offset, lookAhead, smoothing, orbit... })`, `stopFollow()`, `isFollowing()`, `shake(degrees, seconds, frequency)` (what is seen turns and dies away in real time; the camera itself stays put), `stopShake()` |
| `time` | `scale()`, `setScale(n)` (slow motion), `isPaused()`, `setPaused(b)`, `elapsed()`, `delta()`, `after(seconds, fn)` and `every(seconds, fn)` (timers on game time, return a handle), `cancel(handle)` |
| `physics` | `raycast(origin, direction, distance, { layers = {"enemy"}, ignore = self, characters = true })` (a table with `entity`, `point`, `normal`, `distance`; every option is optional: `ignore` is an entity or a list of them, and rays pass through character controllers unless `characters` is set), `overlapSphere(center, radius, options)` and `overlapBox(center, halfExtents, rotation, options)` (the entities whose bodies overlap the shape), `sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options)` (a capsule moved and turned across a frame: the hits, nearest first, once per entity), `gravity()`, `setGravity(v)`; collision layers: `addLayer(name)`, `layers()`, `setLayersCollide(a, b, bool)`, `layersCollide(a, b)` |
| `nav` | `build({ min, max, cellSize, agentRadius, agentHeight, maxSlope, stepHeight })` (all optional; without `min` and `max` it covers the static bodies), `path(from, to)` (a table of `vec3` on the ground, or `nil` if there is no way), `walkable(point)` |
| `sound` | `play(path, volume, pitch)` and `playAt(path, position, volume, pitch)` (return a handle for `stop(handle)`, `setVolume(handle, v)`, `isPlaying(handle)`), `preload(path)`, `music(path, volume, loop)` (the base track; returns a handle), `pushMusic(path, { volume, loop, fade, priority })` and `popMusic(handle, fade)` (the music stack), `currentMusic()`, `musicStack()`, `setMusicVolume(v, handle)`, `stopMusic(handle)`, `isMusicPlaying(handle)` |
| `ui` | `load(path)` (an RmlUi document), `text(id, value)`, `show(id, visible)`, `class(id, name, on)`, `style(id, property, value)`, `attribute(id, name, value)`, `onClick(id, function)`; data binding: `model(name, values)`, `findModel(name)`, `removeModel(name)`, `snapshot(value)` (see [Data models in Lua](ui.md#data-models-in-lua)); the pause menu: `pauseMenu(enabled or options)` (returns its `Menu`: `ui.pauseMenu():open(screen)`, `:close()`, `:isOpen()`) |
| `settings` | The player's options: `get(name)`, `set(name, value)`, `step(name, dir)`, `choices(name)`, `label(name)`, `enabled(name)`, `kind(name)`, `range(name)`, `names()`, `reset(name)`; see [Player settings](ui.md#player-settings) |
| `save` | `set(key, value)` (a number, string, boolean, or a table of those, nested), `get(key, default)`, `has(key)`, `remove(key)`, `write()` |

`require("name")` loads `assets/scripts/name.lua`, or else the module at that path in `assets/`
(`require("games/duel/scripts/combat/stamina")`); a module is loaded once, and when its
file changes while the game runs it is brought up to date in place: the table everyone already holds gets the new functions
and values, objects made with it get the new methods, a field the new file does not have stays (state the game made
while it ran), and what the file sets and the module's own `local` variables start over. A function copied out of the module before
(`local spend = Stamina.spend`) stays the old one. A file with an error is reported and changes nothing. `print` writes to the engine's log. C++ hands its own functions
to scripts with sol2:

```cpp
#include <sol/sol.hpp>
engine.scripts().lua()["celebrate"] = [&] { /* ... */ };   // in Lua: celebrate()
```

### Particles from scripts

An entity's `ParticleEmitter` (made in the editor or a scene file, or with `entity:addParticles()`) is `entity.particles` (nil without one): `active`, `emitRate`, `lifetime`, `speed`, `speedVariance`, `size`, `sizeDecay`, `gravity`, `startColor` and `endColor` (an rgb `vec3`; `startAlpha` and `endAlpha` are the alphas, so setting a color keeps its alpha), `direction`, `offset`, `spread`, `maxParticles`, `additive`, `friction`, `shape` (`"cone"`, `"sphere"`, `"box"`, `"ring"`) and the shape's own `radius`, `surfaceOnly`, `innerRadius`, `outerRadius`, `thickness`, `halfExtents`; `count` is how many are alive. `entity.particles` (like `entity.light` and `entity.transform`) is a handle that looks the component up at every use, so keeping it in a variable is safe: once the entity or the emitter is gone, using it is a Lua error ("the entity's ParticleEmitter is gone"), never a crash; a vector field reads as a copy (assign a whole `vec3` to change it). A change applies to the particles emitted from then on. `entity:burst(count)` emits `count` particles at once from where the entity is, **whether the emitter is active or not** (an emitter with `active = false` only bursts: explosions, sparks), up to `maxParticles`; `entity:clearParticles()` removes the live ones; `entity:removeParticles()` takes the component off. Space Aliens has one explosion prefab: `game.explode` sets its colors from the alien's row, scales it for the ship, and bursts it.

```lua
local boom = engine.spawn("prefabs/explosion.json", position)   -- its emitter is inactive in the prefab
boom.particles.startColor = vec3(1, 0.2, 0.1)
boom.particles.endColor = vec3(0.3, 0.05, 0.03)
boom:burst(35)
```

### Trails and camera shake

A `Trail` is a ribbon behind an edge that moves. `entity:addTrail()` adds one (with a hitbox, along the blade), and `entity.trail` is it (nil without one): `active`, `start` and `tip` (the edge, in the entity's own space), `lifetime`, `startColor`/`startAlpha`, `endColor`/`endAlpha`, `additive`. It is also in the editor's Add component menu and saved with the scene. A teleport leaves no ribbon across the map.

```lua
local ribbon = sword:addTrail()
ribbon.active = false                       -- later, only while the swing can hurt: ribbon.active = true
ribbon.startColor, ribbon.startAlpha = vec3(0.7, 0.85, 1), 0.4
camera.shake(1)                             -- a blow; 3 is an explosion
camera.shake(0.6, 1.2)                      -- degrees, seconds: a long rumble
```

### Camera roll, sound pitch and simulated input

`camera.lookAt(from, target, up)` takes an optional `up`, what the top of the screen points at (the world's up when left out), so a camera can roll: banking by `r` radians is `camera.lookAt(eye, target, up * math.cos(r) + right * math.sin(r))`, with `right = forward:cross(vec3(0, 1, 0)):normalized()`. Only the part of `up` across the view counts, and a `lookAt` without it straightens the view. `camera.up()` reads it back. `sound.playAt(path, position, volume, pitch)` and `entity:sound(path, volume, pitch)` take a pitch, like `sound.play`.

`input.simulateKey(name, down)`, `input.simulateMouseMove(x, y)`, `input.simulateMouseButton(button, down)` and `input.simulateGamepad(name, value)` are for tests, demos and automation: they push SDL events for the window, read by the next frame exactly like real ones, so actions (`input.pressed("fire")`), `input.key`, the game UI (a click lands on the button under the simulated cursor, window pixels) and the editor's panels all react as they do to hardware. A key stays down until its release is simulated (`input.simulateKey("Space", false)`). In C++ they are `engine.input().simulateKey(name, down)` and friends. Space Aliens' tests and smoke script fire by simulating Space.

### Who owns what a script opens

Scripts come in two layers. The game script (with the `--script` side script, and C++) lives the whole game: the main
menu, the HUD, the pause menu, the score and the music across levels are its, and stay until it closes them. An entity
script lives and dies with its entity, and so with its scene. So what an entity script opens belongs to that entity and
goes away with it: the documents it loads (`ui.load`), the menus it opens (`ui.menu`), the music it starts
(`sound.music`, and the tracks it pushes with `sound.pushMusic`, which are popped), the data models it makes (`ui.model`, removed after its documents close), the timers (`time.after`, `time.every`) and tweens (`tween.value`) it starts, and the click handlers it
adds (`ui.onClick`). This holds whether the entity is destroyed, its scene is unloaded or replaced, a streamed area goes
away, or the editor's Stop ends the session. It also holds for what the entity's coroutines (`self:run`) and callbacks
(a timer, a tween, a click handler) open, since they run as the entity's script.

```lua
-- scripts/boss.lua, on the boss entity
function onStart(self)
  ui.load("ui/boss.rml")                  -- the boss's health bar
  sound.music("sounds/boss.ogg")          -- the fight's music
end
-- Both are gone when the boss dies, and when the area it is in is streamed out.
```

A document or menu that the game script (or another entity) also opened stays open until the last holder lets go: the
game script holding it counts as a holder that never goes, and a `ui.load` from the game script after the entity's
promotes it to the game's. `ui.unload` still closes a document for everyone. A `tween.to` of an entity belongs to that
entity, as before. C++ code that calls the same API (`engine.ui().load`, `engine.time().after`...) is the game's, and
nothing releases it: pass an owner entity to `GameTime::after`, `every`, `GameTween::value` and `GameUI::onClick` to
have it go with that entity.

## Tweens and coroutines

`engine.tween()` ([`GameTween`](../src/engine/gameTween.h)) animates an entity's position, rotation, scale, color or emission (the glow
color), its light's intensity, or any number, over some seconds with an easing curve (`Linear`, and `EaseIn`, `EaseOut`
or `EaseInOut` with `Quad`, `Cubic`, `Sine`, `Back`, `Elastic` or `Bounce`: `Ease::EaseOutBack`), ending
exactly on the value and then calling a completion callback. Tweens run on game time like timers: a pause or a slow
motion holds them, a destroyed entity's tween stops, a new tween of the same property replaces the old one.

```cpp
engine.tween().to(coin, TweenProperty::Scale, glm::vec3(0.01f), 0.2f, Ease::EaseInCubic, [coin]() mutable { coin.destroy(); });
engine.tween().value(0.0f, 1.0f, 2.0f, Ease::Linear, [&](float v) { fade = v; });
```
```lua
tween.to(self, "scale", vec3(0.01), 0.2, "easeInCubic", function() self:destroy() end)
```

In Lua, `engine.run(function() ... end)` starts a coroutine in which `wait(seconds)` suspends for game time (so it follows
the time scale and stands still while paused); `wait()` lasts until the next frame. `self:run(fn)` is the same for a
coroutine that ends when the entity is destroyed (`engine.run`'s lasts across scene loads; `engine.stop(handle)` ends
either). An error inside is reported on screen like any script error. Waits end on a frame boundary.

```lua
engine.run(function()
  ui.text("message", "Get ready")
  wait(2)
  ui.text("message", "Go!")
end)
```

## Tags

A `Tags` component holds a few labels per entity, for finding groups without a component of their own:
`entity.addTag("enemy")`, `removeTag`, `hasTag`, `tags()`, `engine.findTagged("enemy")` (handles, by entity number),
`EntityDesc::tags` / `engine.create(name, { tags = {"enemy"} })`. They are saved in scenes and prefabs, and edited in the
Properties panel.
