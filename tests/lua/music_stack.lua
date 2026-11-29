-- The music stack from Lua: sound.music is the base, sound.pushMusic goes over it, and popping brings the one below
-- back. The cursors and fades are checked from C++ (musicStackTests.cpp); this is the Lua surface.

test.run(function()
  test.eq(sound.currentMusic(), 0, "nothing plays")
  test.eq(#sound.musicStack(), 0)

  local base = sound.music("sounds/music.wav", 0.4)
  test.ok(base ~= 0)
  test.eq(sound.currentMusic(), base)
  test.eq(sound.isMusicPlaying(), true)

  local boss = sound.pushMusic("sounds/blackhole.flac", { volume = 0.8, priority = 10, fade = 0.2 })
  test.ok(boss ~= 0 and boss ~= base)
  test.eq(sound.currentMusic(), boss)
  local stack = sound.musicStack()
  test.eq(#stack, 2)
  test.eq(stack[1].handle, base)
  test.eq(stack[1].base, true)
  test.eq(stack[2].handle, boss)
  test.eq(stack[2].priority, 10)
  test.near(stack[2].volume, 0.8, 0.001)
  test.eq(sound.isMusicPlaying(base), true, "held under the boss, not gone")

  -- A push with the defaults
  local calm = sound.pushMusic("sounds/music.wav")
  test.eq(sound.currentMusic(), boss, "priority 0 does not take over from 10")
  test.eq(sound.musicStack()[3].priority, 0)

  sound.popMusic(boss, 0.1)
  test.eq(sound.currentMusic(), calm, "the next one down plays")
  sound.popMusic(calm)
  test.eq(sound.currentMusic(), base)
  sound.popMusic(calm) -- twice: nothing
  sound.popMusic(123456)
  test.eq(sound.currentMusic(), base)

  -- sound.music replaces the base as before; stopMusic with a handle that was replaced leaves the new one
  local again = sound.music("sounds/music.wav", 0.4)
  test.ok(again ~= base)
  sound.stopMusic(base)
  test.eq(sound.currentMusic(), again)
  test.eq(sound.isMusicPlaying(base), false)
  sound.stopMusic(again)
  test.eq(sound.currentMusic(), 0)

  -- Pitch of a positioned effect
  test.ok(sound.playAt("sounds/laser.wav", vec3(0, 0, 0), 0.5, 1.5) ~= nil)
  sound.pushMusic("sounds/music.wav", { loop = false })
  sound.stopMusic()
  test.eq(sound.currentMusic(), 0)
end)
