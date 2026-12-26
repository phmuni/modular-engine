-- Blows that two share: a stab in the back, a stab at someone whose guard is broken, and the boss running its blade
-- through whoever it catches, to lift them on it and throw them down. Both play their side of it, held in place by entity:pair (docs/animation.md, "Paired
-- animations"), and nobody can hurt either meanwhile (Duelist:receive).
--
-- The states' windows say when: `wound` is the blade going in, `lift` the one who strikes going on to the next move, and
-- `release` the blade coming out, which is the blow.

local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")

local Critical = {}

-- As data:
--   move, victim  the moves (combat/moves.lua) of who does it and of whom it is done to. Without `move`, it goes on with
--                 the one it is in
--   distance      between the two, for two of the knight's size (see `apart`)
--   turn, bring   as in entity:pair (bring: the victim goes to its place)
--   reach         how far it may begin from
--   bone, along   the victim is held by this bone of who strikes, so far along it, instead of standing at `distance`
--   lift          the move who strikes goes on to, with the victim still on the blade
--   after         what the victim is left doing; without it, the rest of `victim`
--   ring          the dust of a victim thrown to the ground: its radius
Critical.kinds = {
  backstab = { move = "stab", victim = "stabbed", distance = 1.6, turn = 0, reach = 1.8, blow = { damage = 60 }, stop = 0.12 },
  riposte = { move = "stab", victim = "stabbed", distance = 1.5, turn = 180, reach = 2.2, blow = { damage = 85 }, stop = 0.14 },
  impale = { victim = "impaled", bone = "handslot.r", along = 0.95, turn = 180, bring = true, reach = 1.4, lift = "bossHoist",
             blow = { damage = 42 }, stop = 0.14, after = "floored", ring = 1.8 },
}

local BEHIND = 0.75 -- cosine of how far to the side of its back still counts as behind it
local AHEAD = 0.5   -- and of what counts as in front

-- Whether `foe` can be taken hold of now
local function open(self, foe)
  local theirs = foe.duelist
  return theirs and not theirs.fighter:dead() and not theirs:invulnerable() and foe.onGround
      and math.abs(theirs.model.position.y - self.model.position.y) < 0.6
end

-- A distance for the size of the two: the blade is as long as its owner is big, and goes into the middle of the other
local function apart(distance, self, theirs)
  return distance * self.size + 0.3 * (theirs.size - self.size)
end

local function within(self, foe, kind)
  local way, distance = Ground.way(self.entity.position, foe.position, self.entity.forward)
  return distance <= apart(kind.reach, self, foe.duelist) and self.entity.forward:dot(way) > AHEAD, way
end

-- What `self` could do to someone near it now: the kind's name and the foe, or nil
function Critical.find(self)
  for _, foe in ipairs(engine.findTagged(self.foes)) do
    if open(self, foe) then
      local theirs = foe.duelist
      if theirs.performer:doing("guardBroken") then
        local near, way = within(self, foe, Critical.kinds.riposte)
        if near and foe.forward:dot(way) < -AHEAD then
          return "riposte", foe
        end
      end
      local near, way = within(self, foe, Critical.kinds.backstab)
      if near and theirs.backstab and foe.forward:dot(way) > BEHIND then
        return "backstab", foe
      end
    end
  end
end

function Critical.start(self, name, foe)
  local kind, theirs = Critical.kinds[name], foe.duelist
  local moves = self.performer.moves
  local paired = self.entity:pair(foe, {
    state = kind.move and moves[kind.move].state,
    targetState = moves[kind.victim].state,
    bone = kind.bone,
    offset = kind.bone and vec3(0, kind.along, 0) or vec3(0, 0, -apart(kind.distance, self, theirs)),
    turn = kind.turn,
    bringTarget = kind.bring,
  })
  if not paired then
    return false
  end
  if kind.move then
    self.performer:adopt(kind.move)
  end
  theirs:raiseGuard(false)
  theirs.performer:adopt(kind.victim)
  self.critical = { kind = kind, foe = foe }
  self.lastFoe = foe
  return true
end

-- A blade held out (`seize` of its move, while its `seize` window is open): the first one it reaches is taken. A shield
-- does not help; a dodge does.
function Critical.seize(self, name)
  for _, foe in ipairs(engine.findTagged(self.foes)) do
    if open(self, foe) and within(self, foe, Critical.kinds[name]) and Critical.start(self, name, foe) then
      return
    end
  end
end

-- Every frame of whoever began one
function Critical.update(self)
  local critical = self.critical
  if not critical then
    return
  end
  local kind, foe = critical.kind, critical.foe
  if not foe.valid or self.entity:pairedWith() ~= foe then -- broken off: a wall, a ceiling, or one was taken elsewhere
    self.critical = nil
    if foe.valid and kind.after and foe.duelist.performer:doing(kind.victim) then
      foe.duelist.performer:start(kind.after, true) -- it falls, unhurt
    end
    return
  end
  local performer = self.performer
  if not critical.wounded and performer:inWindow("wound") then
    critical.wounded = true
    foe.duelist:bleed(self.entity, 30)
    Feedback.land(kind.stop, "hit", foe:hasTag("player"))
  elseif kind.lift and not critical.lifted and performer:inWindow("lift") then
    critical.lifted = true
    performer:start(kind.lift, true)
  elseif performer:inWindow("release") then
    self.critical = nil
    foe:stopPair()
    if foe.duelist:suffer(kind.blow, self.entity) ~= "killed" and kind.after then
      foe.duelist.performer:start(kind.after, true)
    end
    if kind.ring then
      Feedback.ring(vec3(foe.position.x, self.model.position.y, foe.position.z), kind.ring)
      Feedback.sound("slam", foe.position)
    end
    Feedback.land(kind.stop, "hit", foe:hasTag("player"))
  end
end

return Critical
