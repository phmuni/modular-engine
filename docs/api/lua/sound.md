<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# sound

Sound effects and music. Paths are relative to assets/.

### `sound.play(path, volume, pitch)`

Plays a sound.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |
| `volume` | `number` (optional) | Defaults to 1 |
| `pitch` | `number` (optional) | Defaults to 1 |

Returns `integer` handle For sound.stop, sound.setVolume and sound.isPlaying (0: nothing played).

### SoundPlayAtOptions

| Field | Type | |
| --- | --- | --- |
| `occlusion` | `boolean` (optional) | Whether walls muffle this sound (defaults to true) |

### `sound.playAt(path, position, volume, pitch, options)`

Plays a sound from a position in the world.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |
| `position` | `vec3` |  |
| `volume` | `number` (optional) | Defaults to 1 |
| `pitch` | `number` (optional) | Defaults to 1 (the sound as recorded) |
| `options` | `SoundPlayAtOptions` (optional) |  |

Returns `integer` handle As sound.play returns.

### `sound.stop(handle)`

Stops a sound that is playing (nothing for one that ended).

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |

### `sound.setVolume(handle, volume)`

Changes the volume of a sound that is playing.

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |
| `volume` | `number` |  |

### `sound.isPlaying(handle)`

Whether a sound is still playing.

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |

Returns `boolean`.

### `sound.preload(path)`

Reads a sound in the background, so its first play does not wait for the file.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |

### `sound.music(path, volume, loop)`

Plays music as the base track of the music stack, replacing the base track there (it is audible at once unless a pushed track is over it, and then it waits under it). Started by an entity script, it stops when the entity goes (if it still plays). See sound.pushMusic for tracks over it.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |
| `volume` | `number` (optional) | Defaults to 1 |
| `loop` | `boolean` (optional) | Defaults to true |

Returns `integer` handle For the music calls below, so a handle of replaced music leaves the newer alone (0: nothing played).

### `sound.stopMusic(handle)`

Stops (cuts, no fade) a track of the music stack: the audible one, or the one of the handle if it is still in the stack. The track below the audible one then fades in.

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` (optional) |  |

### `sound.setMusicVolume(volume, handle)`

Changes the volume of the music playing now (or of the music of the handle, if it still plays).

| Argument | Type | |
| --- | --- | --- |
| `volume` | `number` |  |
| `handle` | `integer` (optional) |  |

### `sound.isMusicPlaying(handle)`

Whether the track plays: false once music that does not loop has ended, or for a handle that is no longer in the stack. A track held paused under a higher one still counts. Without a handle, the audible track.

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` (optional) |  |

Returns `boolean`.

### MusicPushOptions

| Field | Type | |
| --- | --- | --- |
| `volume` | `number` (optional) | Defaults to 1 |
| `loop` | `boolean` (optional) | Defaults to true |
| `priority` | `integer` (optional) | The highest priority plays; ties go to the newest. Defaults to 0; the base track (sound.music) is below any |
| `fade` | `number` (optional) | Seconds of the crossfade this push starts, and of the one back when it is popped. Defaults to 1; set, it also fades the track in over silence |

### `sound.pushMusic(path, options)`

Pushes a music track over the stack and returns a handle. The audible track is the one with the highest priority (the newest of equals); the others stay paused where they were (their position is kept), and the switch crossfades. When the audible track is popped (sound.popMusic, or the entity script that pushed it goes away) the next one fades back in from where it paused; the base track (sound.music) is the bottom of the stack. The music still pauses with the pause menu and the editor's freeze, and the crossfades stand still then. One audible track at a time: there are no layered stems, no bar-synced transitions and no stingers.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` |  |
| `options` | `MusicPushOptions` (optional) |  |

Returns `integer` handle (0: nothing played).

### `sound.popMusic(handle, fade)`

Takes a track off the stack (the base track too) with a crossfade to the one below, which resumes where it paused. A handle that is not in the stack does nothing. sound.stopMusic(handle) removes it without the fade.

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |
| `fade` | `number` (optional) | Seconds; defaults to the track's own fade |

### `sound.currentMusic()`

The handle of the audible track (0: none).

Returns `integer`.

### MusicTrack

| Field | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |
| `priority` | `integer` |  |
| `base` | `boolean` | The track of sound.music |
| `gain` | `number` | 0 to 1: how far its crossfade is (1 is the audible track) |
| `playing` | `boolean` | Its stream runs; a track held under another is paused |
| `leaving` | `boolean` | Popped and fading out |
| `cursor` | `number` | How far into its file it is, in PCM frames |
| `volume` | `number` | Its own volume |

### `sound.musicStack()`

The music stack, bottom first, then the tracks fading out.

Returns `MusicTrack[]`.

### `sound.setMusicPausesWithGame(enabled)`

Whether music pauses together with the game's pause menu and resumes where it was. On by default; false lets music play through the pause menu (effects always pause). The editor's Pause always pauses music. The time scale never pauses or bends music.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `sound.musicPausesWithGame()`

Whether music pauses together with the game (see setMusicPausesWithGame).

Returns `boolean`.

### `sound.setOcclusion(enabled)`

Enables or disables wall occlusion for spatial sounds globally (on by default). Off skips all occlusion raycasts.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `sound.occlusion()`

Whether global audio occlusion is enabled.

Returns `boolean`.

### `sound.setOcclusionLayers(layers)`

Sets which collision layers block spatial sounds (by default every layer). Only static and kinematic non-sensor bodies on these layers muffle sound.

| Argument | Type | |
| --- | --- | --- |
| `layers` | `string[]` |  |

### `sound.occlusionLayers()`

The collision layers currently used for audio occlusion.

Returns `string[]`.

### `sound.reverb()`

The reverb sound effects go through now: the reverb zones around the listener, mixed and smoothed (wet 0 = none).

Returns `{wet: number, roomSize: number, damping: number, width: number}`.
