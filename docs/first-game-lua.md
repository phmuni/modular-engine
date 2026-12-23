# A first game in Lua

Rocks fall from the sky; stay alive as long as you can. It takes four files and uses what most games need: input,
physics, a HUD, a score and a saved record. The same game is [in C++](first-game-cpp.md).

Start from an empty project:

```bash
./bin/launcher/launcher --create ~/Games/Dodge lua --empty
cd ~/Games/Dodge && ./bin/Dodge
```

Keep it running: scripts reload when you save them. `game.lua` sets the game up in `onStart`, though, so restart the
game after changing that part.

## 1. The player

An entity gets its behavior from a script. Create `assets/scripts/player.lua`:

```lua
properties = {
  speed = 6, -- units per second
}

function onUpdate(self, dt)
  local direction = vec3(input.axis("moveX"), 0, -input.axis("moveY"))
  self:move(direction * self.speed)
end
```

- `onUpdate` runs every frame, and `self` is the entity.
- `moveX` and `moveY` are axes from `assets/input.json`, which maps them to `W` `A` `S` `D`, the arrows and a gamepad.
- `move` takes a velocity and goes through the character controller, so the player stops at walls and stays on the ground.
- `properties` are values the editor shows for each entity.

## 2. The rocks

Create `assets/scripts/rock.lua`:

```lua
-- A physics body touched another one
function onContact(self, other)
  if other.name == "Player" then
    game.over()
  elseif not self.landed then
    self.landed = true
    self:run(function()
      wait(1.5)
      self:destroy()
    end)
  end
end
```

- `onContact` runs when the entity's physics body touches another.
- `self:run` starts a function that can `wait`. It ends by itself if the entity is destroyed first.
- `game` is a table that every script shares. `game.over` comes in step 4.

## 3. What the player sees

Create `assets/ui/hud.rml`, a document of the engine's UI (HTML-like markup and CSS):

```html
<rml>
<head>
  <title>HUD</title>
  <style>
    body { font-family: Inter; width: 100%; height: 100%; pointer-events: none; color: #f2f2f4; }
    #panel { display: block; position: absolute; top: 20px; left: 20px; font-size: 24px; }
    #message { display: block; position: absolute; top: 40%; width: 100%; text-align: center; font-size: 40px; }
  </style>
</head>
<body>
  <div id="panel">Time <span id="time">0</span>  Best <span id="best">0</span></div>
  <div id="message"></div>
</body>
</rml>
```

Scripts change the text of an element by its `id`: `ui.text("time", "3.2")`.

## 4. The rules

Replace `assets/scripts/game.lua`, the script that runs for the whole game. First, what makes a rock and what starts a round:

```lua
local function dropRock()
  engine.create("Rock", {
    model = "sphere",
    position = vec3(math.random(-8, 8), 12, math.random(-8, 8)),
    color = vec3(0.45, 0.4, 0.38),
    body = "dynamic",
    shape = "sphere",
    script = "scripts/rock.lua",
    tags = { "rock" },
  })
end

local function startRound()
  for _, rock in ipairs(engine.findTagged("rock")) do
    rock:destroy()
  end
  engine.create("Player", {
    model = "box",
    position = vec3(0, 1, 0),
    scale = vec3(0.8),
    color = vec3(0.2, 0.55, 1),
    character = { radius = 0.4, height = 0.8 },
    script = "scripts/player.lua",
  })
  camera.follow(engine.find("Player"), { offset = vec3(0, 9, 11), smoothing = 0.1 })
  game.time = 0
  game.playing = true
  ui.text("message", "")
end
```

`engine.create` builds an entity from a description; everything in it is optional. `body = "dynamic"` makes it fall, and
`character` makes a walking body. The tag lets `engine.findTagged` find every rock again.

Then the end of a round, below it in the same file:

```lua
-- rock.lua calls this when a rock hits the player
function game.over()
  if not game.playing then return end
  game.playing = false
  engine.find("Player"):destroy()
  if game.time > game.best then
    game.best = game.time
    save.set("best", game.best)
    save.write()
  end
  ui.text("best", string.format("%.1f", game.best))
  ui.text("message", "Space to try again")
end
```

`save.set` keeps a value between runs of the game.

And last, the start of the game and its clock:

```lua
function onStart()
  ui.load("ui/hud.rml")
  game.best = save.get("best", 0)
  ui.text("best", string.format("%.1f", game.best))
  time.every(0.4, function()
    if game.playing then dropRock() end
  end)
  startRound()
end

function onUpdate(dt)
  if game.playing then
    game.time = game.time + dt
    ui.text("time", string.format("%.1f", game.time))
  elseif input.pressed("jump") then
    startRound()
  end
end
```

`time.every` follows the game's time, so it stands still while the game is paused.

Restart the game and play: walk with `W` `A` `S` `D`, and press `Space` after you are hit.

## Where to go from here

- Call `ui.pauseMenu(true)` in `onStart` for an Escape menu with options.
- Put walls in the level: `F2`, add a box, give it a static RigidBody, and save the scene.
- Make it harder with time: drop rocks more often, or make them fall faster with `physics.setGravity`.
- Read [how a game is put together](concepts.md), and look names up in the [Lua reference](api/README.md#lua).
