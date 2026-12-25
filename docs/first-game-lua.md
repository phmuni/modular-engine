# A first game in Lua

![Dodge: a glowing ball in a night arena, a burning meteor falling and the red circles where the next ones land](images/dodge.png)

Meteors rain on the arena, faster and faster; stay out of the red circles as long as you can. The game has a title, a
HUD, sound, particles, a saved record and a pause menu, in about 150 lines of Lua. The same game is
[in C++](first-game-cpp.md).

Start from an empty project, and take two sounds from the engine's examples:

```bash
./bin/launcher/launcher --create ~/Games/Dodge lua --empty
mkdir ~/Games/Dodge/assets/sounds
cp examples/assets/sounds/explosion.wav examples/assets/sounds/player_hit.wav ~/Games/Dodge/assets/sounds/
cd ~/Games/Dodge
```

The first two steps are data: what things look like. The scripts of steps 4 to 6 only say what happens.

## 1. The arena

Replace `assets/scenes/level.json`: a dim blue moon, a night sky, a floor and four glowing walls.

```json
{
  "format": "keep-scene",
  "version": 3,
  "entities": [
    { "name": "Moon", "components": {
      "Transform": {},
      "Light": { "type": "directional", "direction": [-0.5, -1.0, -0.4], "color": [0.55, 0.65, 1.0], "intensity": 0.5,
                 "castShadows": true } } },
    { "name": "Sky", "components": {
      "Skybox": { "color": [0.012, 0.016, 0.04], "ambientColor": [0.4, 0.5, 1.0], "ambientIntensity": 0.12 } } },
    { "name": "Floor", "components": {
      "Transform": { "position": [0, -0.1, 0], "scale": [20, 0.2, 20] },
      "Model": { "path": "../assets/models/box/box.obj", "parts": [{ "part": 0, "color": [0.05, 0.07, 0.14] }] },
      "RigidBody": { "type": "static" } } },
    { "name": "WallNorth", "components": {
      "Transform": { "position": [0, 0.2, -10], "scale": [20.3, 0.4, 0.3] },
      "Model": { "path": "../assets/models/box/box.obj",
                 "parts": [{ "part": 0, "emission": { "color": [0.2, 0.5, 1.0], "strength": 1.2 } }] },
      "RigidBody": { "type": "static" } } },
    { "name": "WallSouth", "components": {
      "Transform": { "position": [0, 0.2, 10], "scale": [20.3, 0.4, 0.3] },
      "Model": { "path": "../assets/models/box/box.obj",
                 "parts": [{ "part": 0, "emission": { "color": [0.2, 0.5, 1.0], "strength": 1.2 } }] },
      "RigidBody": { "type": "static" } } },
    { "name": "WallWest", "components": {
      "Transform": { "position": [-10, 0.2, 0], "scale": [0.3, 0.4, 20.3] },
      "Model": { "path": "../assets/models/box/box.obj",
                 "parts": [{ "part": 0, "emission": { "color": [0.2, 0.5, 1.0], "strength": 1.2 } }] },
      "RigidBody": { "type": "static" } } },
    { "name": "WallEast", "components": {
      "Transform": { "position": [10, 0.2, 0], "scale": [0.3, 0.4, 20.3] },
      "Model": { "path": "../assets/models/box/box.obj",
                 "parts": [{ "part": 0, "emission": { "color": [0.2, 0.5, 1.0], "strength": 1.2 } }] },
      "RigidBody": { "type": "static" } } }
  ]
}
```

A scene is a list of entities, each with its components. A static `RigidBody` is what makes the walls stop the player.
You can write scenes by hand, as here, or build them in the editor (`F2`), which saves the same file.

## 2. The prefabs

A prefab is an entity in a file of its own, for scripts to make copies of. Create three in `assets/prefabs/`.

`player.json`, a ball that lights the floor around it:

```json
{
  "format": "keep-scene",
  "version": 3,
  "entities": [
    { "name": "Player", "components": {
      "Transform": { "scale": [0.8, 0.8, 0.8] },
      "Model": { "path": "../assets/models/sphere/sphere.obj",
                 "parts": [{ "part": 0, "color": [0.3, 0.8, 1.0],
                             "emission": { "color": [0.05, 0.8, 0.9], "strength": 1.5 } }] },
      "CharacterController": { "radius": 0.5, "height": 1.0 },
      "Light": { "type": "point", "color": [0.3, 0.8, 1.0], "intensity": 5, "range": 7 },
      "Script": { "path": "scripts/player.lua" } } }
  ]
}
```

`meteor.json`, which falls because its body is dynamic, and leaves a trail of fire:

```json
{
  "format": "keep-scene",
  "version": 3,
  "entities": [
    { "name": "Meteor", "components": {
      "Transform": { "scale": [0.9, 0.9, 0.9] },
      "Model": { "path": "../assets/models/sphere/sphere.obj",
                 "parts": [{ "part": 0, "color": [0.4, 0.15, 0.08],
                             "emission": { "color": [1.0, 0.25, 0.04], "strength": 2 } }] },
      "RigidBody": { "type": "dynamic", "shape": "sphere" },
      "Light": { "type": "point", "color": [1.0, 0.45, 0.15], "intensity": 4, "range": 8 },
      "ParticleEmitter": { "emitRate": 140, "particleLifetime": 0.5, "speed": 0.8, "size": 2.2, "sizeDecay": 0.1,
                           "gravity": [0, 0, 0], "startColor": [1.0, 0.45, 0.1, 0.8], "endColor": [0.6, 0.05, 0.02, 0] },
      "Tags": ["meteor"],
      "Script": { "path": "scripts/meteor.lua" } } }
  ]
}
```

`impact.json`, a flash and sparks. Its emitter is not `active`: it waits for a script to ask for a burst.

```json
{
  "format": "keep-scene",
  "version": 3,
  "entities": [
    { "name": "Impact", "components": {
      "Transform": {},
      "Light": { "type": "point", "color": [1.0, 0.5, 0.2], "intensity": 25, "range": 10 },
      "ParticleEmitter": { "active": false, "emitDirection": [0, 1, 0], "spread": 1.2, "particleLifetime": 0.8,
                           "speed": 7, "speedVariance": 5, "size": 0.9, "sizeDecay": 0.2, "gravity": [0, -9, 0],
                           "startColor": [1.0, 0.6, 0.2, 1], "endColor": [0.8, 0.1, 0.02, 0] } } }
  ]
}
```

## 3. What the player sees

The UI is HTML-like markup and CSS. Create `assets/ui/hud.rml`:

```html
<rml>
<head>
  <title>HUD</title>
  <link type="text/rcss" href="hud.rcss"/>
</head>
<body>
  <div id="clock">
    <div id="time">0.0</div>
    <div class="label">Best <span id="best">0.0</span></div>
  </div>
  <div id="panel">
    <div id="title">DODGE</div>
    <div id="subtitle">Stay out of the red circles</div>
    <div id="action">SPACE to start</div>
  </div>
</body>
</rml>
```

And its style, `assets/ui/hud.rcss`:

```css
body { width: 100%; height: 100%; font-family: Inter; color: #ffffff; pointer-events: none; }
div { display: block; }

#clock { position: absolute; top: 28dp; left: 40dp; }
#time { font-family: Keep Round; font-size: 56dp; font-weight: bold; font-effect: glow(0dp 8dp 0dp 0dp #33bbff88); }
.label { font-size: 14dp; letter-spacing: 3dp; text-transform: uppercase; color: #8fa8d0; }

#panel {
  position: absolute; top: 34%; left: 50%; width: 440dp; margin-left: -220dp; padding: 32dp 0;
  box-sizing: border-box; text-align: center; background-color: #080c1ce0; border: 1dp #3388ff66; border-radius: 16dp;
  opacity: 1; transform: scale(1); transition: opacity transform 0.25s cubic-out;
}
#panel.hidden { opacity: 0; transform: scale(0.9); }
#title { font-family: Keep Round; font-size: 60dp; font-weight: bold; letter-spacing: 4dp; }
#subtitle { margin-top: 4dp; font-size: 18dp; color: #a8bce0; }
#action { margin-top: 24dp; font-size: 16dp; letter-spacing: 3dp; color: #44ccff; animation: 0.9s sine-in-out infinite alternate blink; }
@keyframes blink { from { color: #44ccff; } to { color: #1f5a80; } }
```

Scripts change an element by its `id`: `ui.text("time", "3.2")` its text, and `ui.class("panel", "hidden", true)` its
class, which fades the panel out through the `transition`.

## 4. The player

Create `assets/scripts/player.lua`, the script that `player.json` names:

```lua
properties = {
  speed = 7, -- units per second
}

function onUpdate(self, dt)
  local direction = vec3(input.axis("moveX"), 0, -input.axis("moveY"))
  self:move(direction * self.speed)
end
```

- `onUpdate` runs every frame, and `self` is the entity.
- `moveX` and `moveY` are axes from `assets/input.json`, which maps them to `W` `A` `S` `D`, the arrows and a gamepad.
- `move` takes a velocity and goes through the character controller, so the player stops at the walls.
- `properties` are values the editor shows for each entity.

## 5. The meteors

Create `assets/scripts/meteor.lua`. A meteor shows where it will land, and when, before it does:

```lua
properties = {
  speed = 9,    -- how fast it starts to fall
  radius = 1.7, -- how far from the impact it still hits
}

-- A flat glowing disc on the floor
local function disc(self, size, color, height)
  return engine.create("Mark", {
    model = "cylinder",
    position = vec3(self.position.x, height, self.position.z),
    scale = vec3(size, 0.01, size),
    color = vec3(0),
    emission = color,
    glow = 1,
    tags = { "meteor" },
  })
end

function onStart(self)
  self.velocity = vec3(0, -self.speed, 0)
  -- The danger area, and a brighter disc that fills it by the time the meteor lands
  self.area = disc(self, self.radius * 2, vec3(0.25, 0.03, 0.02), 0.03)
  self.fill = disc(self, 0.1, vec3(1, 0.15, 0.05), 0.04)
  tween.to(self.fill, "scale", vec3(self.radius * 2, 0.01, self.radius * 2), 1)
end

-- Its physics body touched another one
function onContact(self, other)
  if self.landed then return end
  self.landed = true
  self.area:destroy()
  self.fill:destroy()
  game.impact(self.position, self.radius)
  self:destroy()
end
```

- `engine.create` builds an entity from a description, with no prefab; everything in it is optional.
- `tween.to` animates a property over time.
- `onContact` runs when the entity's physics body touches another.
- `game` is a table that every script shares. `game.impact` comes next.

## 6. The rules

Replace `assets/scripts/game.lua`, the script that runs for the whole game. First, what it makes:

```lua
-- A flash and sparks that go away by themselves
local function burst(position, count)
  local entity = engine.spawn("prefabs/impact.json", position + vec3(0, 0.5, 0))
  entity:burst(count)
  tween.to(entity, "intensity", 0, 0.5)
  entity:run(function()
    wait(1)
    entity:destroy()
  end)
  return entity
end

local function layTiles()
  for x = -9, 9, 2 do
    for z = -9, 9, 2 do
      engine.create("Tile", { model = "box", position = vec3(x, 0, z), scale = vec3(1.92, 0.04, 1.92),
                              color = vec3(0.16, 0.18, 0.27) })
    end
  end
end

local function dropMeteor()
  local x, z = math.random() * 18 - 9, math.random() * 18 - 9
  if math.random() < 0.35 then -- some are aimed, so standing still is no way out
    x, z = game.player.position.x, game.player.position.z
  end
  engine.spawn("prefabs/meteor.json", vec3(x, 14, z))
end
```

`run` starts a function that can `wait`. It ends by itself if the entity is destroyed first.

The player is kept in `game`, not in a local: saving a script while the game runs loads it again, with its locals gone.

Below it, a round's start and end:

```lua
local function startRound()
  for _, entity in ipairs(engine.findTagged("meteor")) do
    entity:destroy()
  end
  game.player = engine.spawn("prefabs/player.json", vec3(0, 0.6, 0))
  camera.follow(game.player, { offset = vec3(0, 20, 12), smoothing = 0.15, followRotation = false })
  game.time = 0
  game.nextMeteor = 0.5
  game.playing = true
  game.hit = false
  ui.class("panel", "hidden", true)
end

local function endRound()
  game.playing = false
  game.canRestart = false
  local record = game.time > game.best
  if record then
    game.best = game.time
    save.set("best", game.best)
    save.write()
  end

  burst(game.player.position, 150).particles.startColor = vec3(0.3, 0.9, 1)
  game.player:destroy()
  sound.play("sounds/player_hit.wav")
  camera.shake(3, 0.6)
  time.setScale(0.2) -- a moment of slow motion, then the panel
  time.after(0.2, function()
    time.setScale(1)
    game.canRestart = true
    ui.text("title", string.format("%.1f s", game.time))
    ui.text("subtitle", record and "New record!" or string.format("Best %.1f s", game.best))
    ui.text("action", "SPACE to try again")
    ui.text("best", string.format("%.1f", game.best))
    ui.class("panel", "hidden", false)
  end)
end
```

- The tag `meteor`, which the marks have too, lets `engine.findTagged` find what the last round left.
- `save.set` keeps a value between runs of the game.
- `time.after` follows the game's time, so 0.2 seconds at a fifth of the speed take one real second.

And last, the impacts, the start of the game and its clock:

```lua
-- meteor.lua calls this where one lands
function game.impact(position, radius)
  burst(position, 60)
  camera.shake(0.5, 0.2)
  sound.playAt("sounds/explosion.wav", position, 0.5, 0.8 + math.random() * 0.4)

  if game.playing and vec3.distance(game.player.position, position) < radius then
    game.hit = true
  end
end

function onStart()
  layTiles()
  ui.load("ui/hud.rml")
  ui.pauseMenu(true) -- Escape
  camera.setFov(45)
  camera.lookAt(vec3(0, 20, 12), vec3(0, 0, 0))
  game.playing = false
  game.canRestart = true
  game.best = save.get("best", 0)
  ui.text("best", string.format("%.1f", game.best))
end

function onUpdate(dt)
  if not game.playing then
    if game.canRestart and input.pressed("jump") then startRound() end
    return
  end
  if game.hit then
    endRound()
    return
  end
  game.time = game.time + dt
  ui.text("time", string.format("%.1f", game.time))

  game.nextMeteor = game.nextMeteor - dt
  if game.nextMeteor <= 0 then
    dropMeteor()
    game.nextMeteor = math.max(0.2, 0.8 - game.time * 0.012) -- more and more of them
  end
end
```

`game.impact` only notes the hit, and `onUpdate` ends the round. Timers belong to the script that is running when they
are made: one made inside the meteor's `onContact` would be cancelled with the meteor, and leave the game in slow motion.

## 7. Play

```bash
./bin/Dodge
```

`Space` starts, `W` `A` `S` `D` moves and `Escape` pauses. Keep it running while you change things: scripts reload when
you save them. What `onStart` does needs a restart.

## Where to go from here

- Change how it plays: the player's and the meteors' `properties`, or the numbers at the end of `onUpdate`.
- Open the editor with `F2` and put obstacles in the arena: a box with a static RigidBody.
- Add music with `sound.music`, or a dash with `Space` and a [trail](api/lua/entity.md) behind it.
- Share it: [Export](projects.md) makes a folder that runs without the engine.
- Read [how a game is put together](concepts.md), and look names up in the [Lua reference](api/README.md#lua).
