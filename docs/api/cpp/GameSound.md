<!-- Written by tools/generate_api_docs.py from src/engine/gameSound.h: edit the comments there, not this file. -->

# GameSound

Declared in [`engine/gameSound.h`](../../../src/engine/gameSound.h).

The game API for sound: effects, the music stack, and what walls and reverb zones do to them. Lua's `sound` table is this class (see scripting/lua), reached from C++ as engine.sound(). A sound that belongs to an entity is its AudioSource component instead (GameEntity::playAudio).

WAV, MP3 and FLAC. Effects pause with the game (the pause menu, the editor's freeze) and follow the time scale. Music pauses with them too (setMusicPausesWithGame(false) keeps it playing through the pause menu) and ignores the time scale.

### `preload`

Audio (WAV, MP3, FLAC). Effects pause with the game (the pause menu, the editor's freeze) and follow the time scale. Music pauses with them too (setMusicPausesWithGame(false) keeps it playing through the pause menu) and ignores the time scale. Decodes a sound in the background, so its first play does not wait for the file

```cpp
void preload(std::string_view path);
```

### `play`

Fire-and-forget effect, heard the same anywhere The effect calls return a handle (0: nothing played) to stop or quiet it while it plays; one that ended is simply not found by these.

```cpp
uint32_t play(std::string_view path, float volume = 1.0f, float pitch = 1.0f);
```

### `playAt`, `stop`, `setVolume`, `isPlaying`

Fire-and-forget effect placed in the world, panned and faded relative to the camera

```cpp
uint32_t playAt(std::string_view path, glm::vec3 position, float volume = 1.0f, float pitch = 1.0f,
                bool occlusion = true);
void stop(uint32_t sound);
void setVolume(uint32_t sound, float volume);
bool isPlaying(uint32_t sound);
```

### `playMusic`

Streams from disk, replacing the music already playing; returns a handle (0: nothing plays) like the effects do. The calls below take it to leave newer music alone; without one (0) they mean the music playing now.

```cpp
uint32_t playMusic(std::string_view path, float volume = 1.0f, bool loop = true);
```

### `pushMusic`

Music is a stack (see AudioSystem): playMusic is its base track; pushMusic adds a track over it, and the one with the highest priority (the newest of equals) is audible while the others stay paused where they were. A push or a pop crossfades (a second, or options.fade) and the track below resumes from its cursor. One audible track at a time: no layered stems, no bar-synced transitions or stingers. Returns a handle (0: nothing plays).

```cpp
uint32_t pushMusic(std::string_view path, const MusicOptions &options = {});
```

### `popMusic`

Takes the track off the stack with a crossfade (`fade` seconds, else the track's own); stopMusic cuts it instead

```cpp
void popMusic(uint32_t music, std::optional<float> fade = std::nullopt);
```

### `currentMusic`, `musicStack`, `stopMusic`, `setMusicVolume`

The handle of the audible track (0: none), and the whole stack, bottom first then the tracks fading out

```cpp
uint32_t currentMusic();
std::vector<MusicState> musicStack();
void stopMusic(uint32_t music = 0);
void setMusicVolume(float volume, uint32_t music = 0);
```

### `isMusicPlaying`

False once music that does not loop has ended

```cpp
bool isMusicPlaying(uint32_t music = 0);
```

### `setMusicPausesWithGame`, `musicPausesWithGame`

Whether music pauses (where it is) with the game's own pause menu and resumes with it. On by default; off lets music play through the pause menu. (The editor's freeze pauses music either way.)

```cpp
void setMusicPausesWithGame(bool enabled);
bool musicPausesWithGame() const;
```

### `setOcclusion`, `occlusion`

Whether walls muffle spatial sounds (on by default). Off casts no occlusion rays.

```cpp
void setOcclusion(bool enabled);
bool occlusion() const;
```

### `setOcclusionLayers`, `occlusionLayers`

Collision layers (bitmask, see CollisionLayers::maskOf) whose static and kinematic bodies muffle spatial sounds

```cpp
void setOcclusionLayers(uint32_t mask);
uint32_t occlusionLayers() const;
```

### `reverb`

The reverb the sound effects go through now: the ReverbZones around the listener, mixed and smoothed (wet 0: none)

```cpp
AudioSystem::Reverb reverb() const;
```
