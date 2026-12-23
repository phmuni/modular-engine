-- Where the player comes back to, and what a rest does to the world. It is kept in a save slot, so it survives the game
-- being closed. Whoever rests, dies or stays dead calls this; it knows nothing of bonfires or screens.
--
-- An enemy that a rest brings back is tagged "enemy", has "respawn": true in its scene file (its saved state is
-- forgotten, also when its area is not loaded now) and, for when it is loaded, a `duelist.onPlayerReturned`.

local Checkpoint = {}

local SLOT = 1

-- The scene as saves name it, from assets/ on: the game's folder may move
local function sceneName()
  local path = engine.activeScene()
  return path:match(".*assets/(.+)$") or path
end

-- Picks the save slot, once; before anything is read from it
function Checkpoint.open()
  if not save.slot() then
    save.useSlot(SLOT)
  end
end

-- `entity` comes back here from now on
function Checkpoint.set(entity)
  local position = entity.position
  save.setSlotValue("checkpoint", { scene = sceneName(), x = position.x, y = position.y, z = position.z,
                                    yaw = entity.rotation.y })
end

-- The position and rotation of the last one, or nil when there is none in this scene
function Checkpoint.get()
  local place = save.slotValue("checkpoint")
  if place and place.scene == sceneName() then
    return vec3(place.x, place.y, place.z), vec3(0, place.yaw, 0)
  end
end

-- Everyone that comes back does. The slot writes itself (autosave), except in the editor's Play. Before a teleport of the
-- player, not after: these move too, and the engine waits for the areas around the last one to teleport.
function Checkpoint.restWorld()
  save.respawn()
  for _, enemy in ipairs(engine.findTagged("enemy")) do
    if enemy.duelist and enemy.duelist.onPlayerReturned then
      enemy.duelist.onPlayerReturned()
    end
  end
end

return Checkpoint
