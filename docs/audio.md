# Audio

Effects, music, occlusion and reverb. Part of the [documentation](README.md).

Sounds are WAV, MP3 or FLAC files, with paths relative to `bin/` like models. The listener is the active camera.

```cpp
void setup(Engine& engine) override {
    engine.sound().preload("../assets/sounds/explosion.wav"); // decoded in the background
    engine.sound().playMusic("../assets/sounds/music.wav", 0.4f);  // streamed from disk, loops
}

// Fire-and-forget effects: heard the same anywhere, or placed in the world
engine.sound().play("../assets/sounds/laser.wav", 0.35f);
engine.sound().playAt("../assets/sounds/explosion.wav", position, 0.8f, /*pitch*/ 1.05f);

// A sound that follows an entity
Entity fan = engine.entities()
                 .create("Fan")
                 .withModel("../assets/models/box/box.obj", pos, rot, scale)
                 .withSound("../assets/sounds/hum.wav", /*loop*/ true, /*volume*/ 0.6f)
                 .build();
fan.stopAudio();  // an entity's AudioSource, from its handle: also playAudio, pauseAudio, isAudioPlaying,
                  // setAudioVolume, setAudioPitch, setAudioLoop (Lua: self:stopAudio(), self.audioVolume = 0.5)
uint32_t music = engine.sound().playMusic("../assets/sounds/music.wav"); // a handle like the effects, for stopMusic(music)...
```

**The music stack.** Music is a stack of tracks. `playMusic` (Lua `sound.music`) is its bottom, the base track, and works as it always did: it replaces the base track. `pushMusic(path, { volume, loop, fade, priority })` (Lua `sound.pushMusic`) puts a track over it and returns a handle. One track is audible at a time: the one with the highest priority (ties: the newest; the base track is below every priority), and the others stay paused where they were (their position is kept). The change crossfades, a second by default (`fade` is the crossfade of this push, and of the one back when it is popped; given, it also fades the track in over silence). When the audible track is popped, with `popMusic(handle)` (Lua `sound.popMusic`) or because the entity script that pushed it went away (see [Who owns what a script opens](scripting.md#who-owns-what-a-script-opens)), the track below fades back in from where it paused. `stopMusic(handle)` takes a track out without the fade, and with no handle means the audible track. `currentMusic()` is the audible handle and `musicStack()` lists the tracks (handle, priority, gain, whether the stream runs, how far into its file it is), for tests. Music pauses with the pause menu and the editor's freeze, and a crossfade stands still then. The limits: one audible track at a time (no layered stems), and no bar-synced transitions or stingers; a track that does not loop and ends stays in the stack, silent, until popped.

```lua
local calm = sound.music("sounds/explore.ogg", 0.5)                          -- the base track
local fight = sound.pushMusic("sounds/boss.ogg", { priority = 10, fade = 2 }) -- crossfades over 2 s
-- ... later
sound.popMusic(fight)                                                         -- the exploring track resumes where it was
```

**Sound behind walls (audio occlusion).** Spatial sounds (`AudioSource` with `spatial = true` and positioned one-shots from `sound.playAt`) within `maxDistance` of the listener are muffled when static or kinematic physics bodies lie between the listener and the source. Music and non-spatial sounds are never occluded, and characters, dynamic bodies, sensors, bodies the listener starts inside, and the source entity (and its children) never block sound. Rays run from the listener to each voice at about 10 Hz (staggered across frames, immediately when a voice starts, and again if either moves more than half the distance between them), counting up to 2 walls: 0 walls = 0, 1 wall = 0.6, 2 or more walls = 0.9. Applied occlusion smooths toward the target with a 0.15 s time constant, multiplying volume by `1 - occlusion * 0.6` and routing the voice through a lazy 2nd-order low-pass filter whose cutoff drops logarithmically from 20 kHz (clear) to 600 Hz (0.9). Turn it off per source (`AudioSource::occlusion`, `entity.audioOcclusion`), per one-shot (`sound.playAt(path, pos, vol, pitch, { occlusion = false })`), or globally (`GameSound::setOcclusion(false)` / `sound.setOcclusion(false)`, which casts no rays), and choose which collision layers block sound with `GameSound::setOcclusionLayers(mask)` / `sound.setOcclusionLayers({ "default", "static" })` (`sound.occlusionLayers()` reads them back). The editor has an `Occlusion` checkbox (plus the live occlusion and cutoff while running) in the `AudioSource` inspector, and **Settings > Debug views > Show audio occlusion** draws the rays and wall hits; see [`examples/assets/scenes/audio_occlusion.json`](../examples/assets/scenes/audio_occlusion.json). Limits: this is line-of-sight occlusion only — no echoes, diffraction around doorways, per-material transmission, or changes to distance fade.

**Reverb zones.** A `ReverbZone` component makes sound effects echo while the listener (the camera) is inside a sphere around its entity (`radius`, at the entity's position; local, like an `AudioSource`): presets `small`, `room`, `bathroom`, `hall` and `cave`, or `roomSize`, `damping`, `wet` and `width` of their own. It fades in over `blendDistance` inside the edge, overlapping zones are laid over each other by `priority`, and the mix is smoothed over about a quarter of a second of real time. Effects go through one Freeverb on the effects bus; music stays dry.

```lua
self:setReverbZone({ preset = "cave", radius = 25, blendDistance = 6 })
print(sound.reverb().wet)   -- what the listener hears now
self:removeReverbZone()
```

The editor has a ReverbZone section and draws the spheres with **Show audio occlusion**. A device with more than two channels plays without reverb.

`AudioSource` also sets pitch, whether it is spatial, and how it fades with distance (`minDistance`, `maxDistance`, `rolloff`). Effects (sources and one-shots) pause with `F7` and follow the time scale; music keeps playing. The Settings panel has master, effects and music volumes, and the Properties panel edits an entity's `AudioSource`. Without an audio device the engine runs silently. See [`src/systems/audio/audioSystem.h`](../src/systems/audio/audioSystem.h).
