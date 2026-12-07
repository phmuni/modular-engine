-- The knight's training dummy: another knight (same model and animation state machine) that stands still facing the
-- player and takes hits. knight.lua calls its `takeHit` field when the sword's damage window touches it: it
-- flinches (the machine's additive `hit` layer), and after `hitsToDie` hits it goes limp (a ragdoll, pushed away from the
-- sword) and gets up again, the pose blending back.
--
-- Like the player, the entity with the CharacterController is the capsule and the model hangs under it.

properties = {
  hitsToDie = 3,  -- hits it takes before it falls
  getUpAfter = 4, -- seconds it lies there
  deathPush = 90, -- the blow that sends it down, kg * units/s: away from the sword
  getUpBlend = 0.6, -- seconds the ragdoll's pose takes to blend back into the animation
}

-- Called by the script that hit it. A dummy that is down takes no hits.
-- `bone` is where the blade struck (hurtboxes, see the scene's Ragdoll component): the head counts twice
local function takeHit(self, attacker, bone)
  if self.down then
    return false
  end
  self.hits = self.hits + (bone == "head" and 2 or 1)
  self.model:trigger("hit")
  if self.hits >= self.hitsToDie then
    self.down = true
    self:removeTag("lockable")
    local push = vec3(0, 0.35, 0)
    if attacker then
      local away = self.position - attacker.position
      away.y = 0
      if away:length() > 0.001 then
        push = away:normalized() + push
      end
    end
    self.model:ragdoll(true, { impulse = push:normalized() * self.deathPush })
    self:run(function()
      wait(self.getUpAfter)
      self.model:ragdoll(false, { blendBack = self.getUpBlend })
      self.hits = 0
      self.down = false
      self:addTag("lockable")
    end)
  end
  return true
end

function onStart(self)
  self.model = self:children()[1]
  self.hits = 0
  self.down = false
  self.takeHit = takeHit -- the way another script reaches it: other:takeHit()
  self:addTag("lockable") -- the player's camera can lock on it
end
