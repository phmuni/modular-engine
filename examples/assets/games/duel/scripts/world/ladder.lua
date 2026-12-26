-- A ladder: the player climbs it with E (player.lua), and the guards come after them. The entity stands at its foot, on the
-- ground, its forward toward the wall; this script makes the rungs and the link (Entity:setNavLink), which is all the
-- engine needs.

properties = {
  height = 3,   -- of the floor above
  over = 1,     -- from its foot to where one stands above, on the level
}

-- As the Climb clip has them, at a knight's size (tools/addClimbClip.py)
local RUNG, FIRST, AWAY = 0.2, 0.12, 0.48
local HALF_WIDTH, RAIL, HANDHOLD = 0.32, 0.05, 0.7
local WOOD = vec3(0.33, 0.21, 0.12)

local function piece(self, place, size)
  local turn = self.rotation
  local box = engine.create(self.name .. " piece", { model = "box", color = WOOD, scale = size, rotation = turn,
    position = self.position + self.right * place.x + vec3(0, place.y, 0) - self.forward * place.z })
  box:setParent(self)
end

function onStart(self)
  local tall = self.height + HANDHOLD
  for _, side in ipairs({ -HALF_WIDTH, HALF_WIDTH }) do
    piece(self, vec3(side, tall / 2, -AWAY), vec3(RAIL, tall, RAIL))
  end
  for y = FIRST, self.height, RUNG do
    piece(self, vec3(0, y, -AWAY), vec3(HALF_WIDTH * 2, 0.035, 0.035))
  end
  self:setNavLink({ type = "climb", to = vec3(0, self.height, -self.over), ledge = self.over })

  self.reach = self.height + 3
  self.prompt = function(entity, player)
    local top = entity.position + vec3(0, entity.height, 0) + entity.forward * entity.over
    local feet = player.position - vec3(0, 0.9, 0)
    if (feet - entity.position):length() < 1.2 then
      return "E   Climb"
    end
    return (feet - top):length() < 1.2 and "E   Climb down" or nil
  end
  self.use = function(entity, player)
    player:climb(entity)
  end
  self:addTag("usable")
end
