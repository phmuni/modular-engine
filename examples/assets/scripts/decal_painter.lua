-- Paints where the mouse points: click for a bullet hole, with B held for blood. Only bullet holes
-- go away by themselves.

function onUpdate(self)
  if not input.click() then
    return
  end
  local origin, direction = engine.screenRay(input.mouse())
  local hit = origin and physics.raycastModels(origin, direction)
  if not hit then
    return
  end
  local blood = input.key("B")
  engine.addDecal{
    position = hit.point,
    normal = hit.normal,
    texture = blood and "textures/decals/blood.png" or "textures/decals/hole.png",
    size = blood and 1.4 or 0.3,
    roughness = blood and 0.25 or 0.9,
    life = blood and 0 or 20,
    fade = 3,
  }
end
