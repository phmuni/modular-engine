-- The level of scenes/character.json: builds the navigation map the enemies walk (scripts/enemy_knight.lua). Everything the
-- level is made of is static, so one build from the scene's bounds covers it. The knight itself has no agent: it is
-- the enemies' business to find a way to it, over this map.

function onStart(self)
  nav.build({ agentRadius = 0.35, agentHeight = 1.8 })
end
