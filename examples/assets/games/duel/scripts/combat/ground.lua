-- Directions on the ground and turning toward them, shared by whoever walks

local Ground = {}

-- The way from one place to another on the ground: a unit vector (or `fallback` when they are at the same place) and the
-- distance
function Ground.way(from, to, fallback)
  local way = vec3(to.x - from.x, 0, to.z - from.z)
  local distance = way:length()
  if distance < 0.001 then
    return fallback or vec3(0, 0, -1), 0
  end
  return way / distance, distance
end

-- Turns an entity toward a direction, `degrees` at most (all the way without it); true once it faces it
function Ground.turn(entity, direction, degrees)
  local wanted = math.deg(math.atan(-direction.x, -direction.z)) -- a heading of 0 looks down -Z
  local rotation = entity.rotation
  local difference = (wanted - rotation.y + 540) % 360 - 180
  local step = math.min(degrees or 360, math.abs(difference))
  rotation.y = rotation.y + (difference < 0 and -step or step)
  entity.rotation = rotation
  return math.abs(difference) < 12
end

return Ground
