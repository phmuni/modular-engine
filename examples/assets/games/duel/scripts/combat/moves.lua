-- The moves, as data: what each costs, does and looks like. Tuning the duel is mostly this file and the windows of
-- animators/duelist.json.
--
--   id       the value of the machine's `action` parameter that enters `state` (the transitions of duelist.json)
--   cost     stamina
--   blow     what it does to whom it hits: damage, poise, and the stamina of a shield that stops it
--   lunge    units per second forward while the `lunge` window is open
--   cancels  another move may follow in its `cancel` window
--   reach    how far from its target a guard starts it
--   stop     seconds the world holds still when it lands: the weight of the blow
--   into     the state the machine goes on to by itself, which is still the move
--   seize    the blow that two share (combat/critical.lua) it begins with whoever it reaches in its `seize` window

return {
  -- The player's
  light1 = { id = 1, state = "light1", cost = 18, lunge = 2.2, cancels = true, stop = 0.05,
             blow = { damage = 18, poise = 14, stamina = 20 } },
  light2 = { id = 2, state = "light2", cost = 18, lunge = 2.6, cancels = true, stop = 0.06,
             blow = { damage = 20, poise = 16, stamina = 22 } },
  heavy = { id = 3, state = "heavy", cost = 34, lunge = 3.6, cancels = true, stop = 0.11,
            blow = { damage = 40, poise = 34, stamina = 45 } },
  dodge = { id = 4, state = "dodge", cost = 22 },
  stab = { state = "stab", cost = 18 }, -- in the back, or at a broken guard: begun by combat/critical.lua, so it has no id

  -- What happens to whoever is hit
  stagger = { id = 5, state = "stagger" },
  guardBroken = { id = 6, state = "guardBroken" },
  stabbed = { state = "stabbed", into = "reel" },
  impaled = { state = "impaled" },
  floored = { id = 15, state = "floored", into = "rise", lunge = -3.5 },

  -- The guard's: the same clips with other timings, so each has to be read
  chop = { id = 7, state = "chop", cost = 20, lunge = 2.4, cancels = true, reach = 1.7, stop = 0.06,
           blow = { damage = 22, poise = 20, stamina = 26 } },
  slash = { id = 8, state = "slash", cost = 18, lunge = 2.4, cancels = true, reach = 1.7, stop = 0.06,
            blow = { damage = 18, poise = 16, stamina = 22 } },
  smash = { id = 9, state = "smash", cost = 38, lunge = 4.5, reach = 2.3, stop = 0.12,
            blow = { damage = 38, poise = 40, stamina = 60 } },

  -- The boss's (boss.lua): the clips again, slow for its size. `reach` is how far a chain follows with it, and `wave` what
  -- its `impact` window sends through the ground (combat/wave.lua)
  bossSweep = { id = 10, state = "bossSweep", lunge = 2.5, cancels = true, reach = 4, stop = 0.08,
                blow = { damage = 20, poise = 28, stamina = 30 } },
  bossChop = { id = 11, state = "bossChop", lunge = 3, cancels = true, reach = 4, stop = 0.1,
               blow = { damage = 24, poise = 34, stamina = 36 } },
  bossLunge = { id = 12, state = "bossLunge", lunge = 11, reach = 8, stop = 0.12,
                blow = { damage = 28, poise = 50, stamina = 45 } },
  bossSlam = { id = 13, state = "bossSlam", lunge = 2, reach = 5, stop = 0.12,
               blow = { damage = 30, poise = 60, stamina = 60 },
               wave = { radius = 4.2, blow = { damage = 16, poise = 40, stamina = 40 } } },
  bossImpale = { id = 16, state = "bossImpale", lunge = 5, reach = 4.5, seize = "impale" },
  bossHoist = { id = 17, state = "bossHoist" }, -- whoever is on its blade, up and then down
  bossRoar = { id = 14, state = "bossRoar" },
}
