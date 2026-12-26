<!-- Written by tools/generate_api_docs.py from src/engine/engine.h: edit the comments there, not this file. -->

# Engine

Declared in `engine/engine.h`.

Main engine class: initialization, game loop, and entity creation interface.

### `shutdown`

```cpp
void shutdown();
```

### `initialize`, `run`

```cpp
bool initialize();
void run(App &app);
```

### `getSystemManager`, `getComponentManager`, `getEntityManager`

```cpp
SystemManager &getSystemManager();
ComponentManager &getComponentManager();
EntityManager &getEntityManager();
```

### `createEntity`, `entities`

```cpp
Entity createEntity();
EntityFactory entities();
```

### `entity`

The game API: what Lua scripts do, for C++ games too. The Lua bindings only convert types and call these, so the two languages stay the same (tools/check_api_parity.py fails the build when one gets ahead). A GameEntity is a cheap handle with the entity's own methods (position, move, destroy, setColor...).

```cpp
GameEntity entity(Entity entity);
```

### `find`, `findAll`

The first entity with this Name (as the scene file and the editor show it), or an empty handle (valid() is false); all of them, by entity number. A linear search: look entities up once (in setup or onSceneLoaded) and keep the handles.

```cpp
GameEntity find(std::string_view name);
std::vector<GameEntity> findAll(std::string_view name);
```

### `findTagged`

Every entity with the tag (see GameEntity::addTag), by entity number. Looks only at tagged entities, so it stays cheap in a big scene; still, find them once and keep the handles rather than asking every frame.

```cpp
std::vector<GameEntity> findTagged(std::string_view tag);
```

### `findWithComponent`

Every entity with the component, named as GameEntity::has takes it ("Model", or a registered game component)

```cpp
std::vector<GameEntity> findWithComponent(std::string_view component);
```

### `create`

An entity from a description: a model (or the engine's box, sphere, cylinder), color, physics body, script...

```cpp
GameEntity create(std::string_view name, const EntityDesc &desc = {});
```

### `spawn`

A copy of a prefab file (an entity and its children, saved by the editor) at `position`, turned `rotation` degrees; an empty handle if the file cannot be read. Its models load on the spot: preloadModel them for a prefab spawned during play.

```cpp
GameEntity spawn(std::string_view prefabPath, glm::vec3 position = glm::vec3(0.0f),
                 glm::vec3 rotation = glm::vec3(0.0f));
```

### `ui`, `camera`, `time`

Changing a game's UI, the active camera and time (the Lua ui, camera and time tables)

```cpp
GameUI &ui();
GameCamera &camera();
GameTime &time();
```

### `tween`

Animating entities and numbers over time (the Lua tween table), on game time like timers

```cpp
GameTween &tween();
```

### `graphics`

The sky color, fog and ambient light of the scene, and the graphics settings (render scale, antialiasing, ...)

```cpp
GameGraphics &graphics();
```

### `sound`, `streaming`, `save`

Sound effects and music, streaming of scenes by distance, and what stays between runs (the Lua sound, streaming and save tables)

```cpp
GameSound &sound();
GameStreaming &streaming();
GameSave &save();
```

### `editing`

The editor's and the tools' side of the engine (Play and Stop, undo, unsaved changes, bakes); not for games

```cpp
EngineEditing &editing();
const EngineEditing &editing() const;
```

### `bakeCubemaps`

Cubemaps (the Cubemap component, see components/cubemap.h and rendering/cubemaps.h): static captures of a place that light the things inside their box, taken when the scene loads or read from a baked file. Nothing happens per frame; these are the ways to take them again. Captures every probe of the open scenes and writes each one's file (assets/probes/&lt;scene file name>/&lt;entity name>.probe, or the probe's own bakedPath when it is an absolute path), setting its bakedPath: the scene changes, so saving it keeps the path. Returns how many were baked. Writes nothing (0) while the editor is testing (Play).

```cpp
int bakeCubemaps();
```

### `cubemapCount`, `cubemapCaptures`

Probes in use now (those with data, not hidden), and how many captures were made since the start

```cpp
int cubemapCount();
int cubemapCaptures();
```

### `bakeLighting`, `clearLighting`

Baked lighting (components/lightmap.h, components/lightProbeVolume.h): works out the light that the static models (isStaticModel) get and bounce from the mixed and baked lights (Light::mode) and the sky, for the open scenes' lightmaps and light probe volumes, and writes it to assets/lighting/&lt;scene file name>/&lt;entity name>.lightmap and .lightprobes; save the scene to keep the paths. bakeLighting does it all before it returns, how many of the two it baked (EngineEditing::startLightingBake does it in the background). Refused while the editor is testing (Play). clearLighting forgets the baked files (how many; the files stay on disk).

```cpp
int bakeLighting();
int clearLighting();
```

### `isLightingStale`

Whether a lightmap or volume, a static model, a mixed or baked light or the sky changed since it was baked

```cpp
bool isLightingStale(Entity entity);
```

### `get`

Component access. get throws, with a message saying whether the entity lacks the component or no longer exists; tryGet returns null instead.

```cpp
template <typename T> T &get(Entity entity);
```

### `tryGet`

```cpp
template <typename T> T *tryGet(Entity entity);
```

### `has`

```cpp
template <typename T> bool has(Entity entity);
```

### `removeComponent`

```cpp
template <typename T> void removeComponent(Entity entity);
```

### `forEachCollision`

Collisions between entities with Collision components, using the positions as they are when called (so move, then ask). forEachCollision&lt;A, B> visits each overlapping pair where one entity has A and the other has B, as fn(Entity, A &, Entity, B &); a pair whose entity was destroyed by an earlier call is skipped.

```cpp
template <typename A, typename B, typename Fn> void forEachCollision(Fn &&fn);
```

### `findCollisions`

Every overlapping pair, each once

```cpp
const std::vector<CollisionEvent> &findCollisions();
```

### `physics`

The physics world: rays, contacts, gravity and the collision layers (the Lua physics table)

```cpp
GamePhysics &physics();
```

### `navigation`

Pathfinding: the map of the walkable ground and the ways over it (the Lua nav table)

```cpp
GameNavigation &navigation();
```

### `scripts`

Lua scripts: entity scripts are Script components; scripts().runGameScript(path) adds one for the whole game

```cpp
ScriptSystem &scripts();
```

### `onAnimationStateChanged`

Calls `listener` whenever a state machine moves to another state (not for its first, default state): the entity, the names of the state it left and the one it entered, and the layer it happened in ("base" for the top-level states). Lua scripts get onStateChanged(self, old, new, layer).

```cpp
void onAnimationStateChanged(
    std::function<void(const GameEntity &, const std::string &, const std::string &, const std::string &)> listener);
```

### `onAnimationEvent`

Calls `listener` for the animation events of every state machine (see docs/animation.md, "Animation events"): the entity and the event, whose phase is Fire for a moment of a clip, and Begin and End for a window of it (the machine always ends what it began, also when the state is left or the machine goes away). They come after the frame's state changes, in the order they happened for each machine; a listener may change anything, the entities it was told of are checked to be alive before each one. Lua scripts get onAnimationEvent(self, name, phase, layer).

```cpp
void onAnimationEvent(std::function<void(const GameEntity &, const AnimationEvent &)> listener);
```

### `onNavLink`

Calls `listener` when an agent starts (true) or ends (false) its way over a NavLink, or a character gets on or off a ladder (GameEntity::climb): it and the link's entity (which may be gone by the end). Lua scripts get onNavLink(self, link, "start" or "end").

```cpp
void onNavLink(std::function<void(const GameEntity &agent, const GameEntity &link, bool started)> listener);
```

### `onPairEnded`

Calls `listener` for each of the two of a GameEntity::pair when it ends: the entity, the other one (which may be gone), and whether it was broken off (stopPair, or one of them was destroyed, went limp or was taken elsewhere) before the animation of either was over. Lua scripts get onPairEnded(self, other, broken).

```cpp
void onPairEnded(std::function<void(const GameEntity &entity, const GameEntity &other, bool broken)> listener);
```

### `registerAction`, `registerCondition`

Actions and conditions of behavior trees written in C++ (see docs/ai.md), by the name the nodes call them; the entity's script is asked first. An action is called every frame until it returns something other than Running: `call.time` is 0 the first time, and `call.stopped` true in a last call when something interrupted it.

```cpp
void registerAction(const std::string &name,
                    std::function<BehaviorStatus(GameEntity &entity, const BehaviorCall &call)> action);
void registerCondition(const std::string &name,
                       std::function<bool(GameEntity &entity, const std::string &with)> condition);
```

### `Ray`, `screenRay`

Picking: the ray from the active camera through a point of the game view (the window's coordinates, like mouse positions; in the editor, measured from the corner of its Game panel), and the nearest model it hits, e.g. pickModel(engine.input().mousePosition())

```cpp
struct Ray {
  glm::vec3 origin;
  glm::vec3 direction; // unit length
};
std::optional<Ray> screenRay(glm::vec2 windowPosition);
```

### `terrainHeight`, `terrainLayer`, `pickModel`

The ground (Terrain) at a place: its height in the world, if there is any, and the layer painted the most there (1 to 4; 0 where there is none), for footsteps and the like

```cpp
std::optional<float> terrainHeight(float x, float z);
int terrainLayer(float x, float z);
std::optional<RayHit> pickModel(glm::vec2 windowPosition);
```

### `addDecal`, `removeDecal`, `clearDecals`, `decalCount`

Decals (see systems/render/decals.h): pictures stuck on the surfaces around a place, such as bullet holes and blood. Those that stay in the scene are Decal components instead. On an animated model one bends with the bones. Its number, or 0 when there is no surface there. They go when the scene is replaced and on Stop.

```cpp
int addDecal(const DecalOptions &options);
bool removeDecal(int id);
void clearDecals();
int decalCount();
```

### `createCameraEntity`

Entity creation utilities

```cpp
Entity createCameraEntity(std::string_view name, glm::vec3 position, float yaw = 0.0f, float pitch = 0.0f,
                          float fov = 90.0f, bool isActive = true);
```

### `activeCamera`

The camera the scene renders from, or null; set it with Camera::lookAt, or its yaw/pitch then Camera::updateFront

```cpp
Camera *activeCamera();
```

### `input`

Keyboard, mouse, gamepads, named actions and text entry (the Lua input table)

```cpp
GameInput &input();
```

### `preloadModel`

Reads a model on a worker thread so a later withModel or create with it does not stall the frame

```cpp
void preloadModel(std::string_view modelPath);
```

### `setToggle`, `isToggled`

```cpp
void setToggle(Toggle toggle, bool value);
bool isToggled(Toggle toggle);
```

### `loadScene`

Replaces all entities (of every open scene) with the file's, which becomes the only open scene, then calls App::onSceneLoaded. Its models are read on worker threads first, so the current scene keeps running until they are ready; the switch happens at the end of that frame. Clears the undo history.

```cpp
void loadScene(std::string_view path);
```

### `loadSceneAdditive`

Opens one more scene next to the ones open, keeping their entities. Like loadScene (models first, entities made at the end of the frame, isLoadingScene is true meanwhile) and it calls App::onSceneLoaded with this file's path when done; loadedScenes() then holds it. Loading a file that is already open does nothing (it is logged). The active scene and the active camera stay as they are: a camera this file marks active only takes the view when there was none. Its collision layers merge with the ones in effect. Clears the undo history, like loadScene.

```cpp
void loadSceneAdditive(std::string_view path);
```

### `unloadScene`

Destroys the scene's entities (and their children) and closes it, at the end of the frame. The last open scene is never unloaded (loadScene replaces it). If it was the active one, the first still open becomes it; if it held the active camera, the first camera of the open scenes takes over. False if no such scene is open, or it is the only one. Clears the undo history.

```cpp
bool unloadScene(std::string_view path);
```

### `loadedScenes`

The open scenes' files in the order they were opened (an untitled scene, with no file yet, is "")

```cpp
std::vector<std::string> loadedScenes() const;
```

### `setActiveScene`

False if that file is not open

```cpp
bool setActiveScene(std::string_view path);
```

### `loadGameLayer`, `unloadGameLayer`, `gameLayerPath`

Loads the Game layer file (player, camera, HUD, managers) into the dedicated Game slot: loaded once before the first scene, survives loadScene, and is reset by editor Stop like everything else. Empty path unloads it.

```cpp
bool loadGameLayer(std::string_view path);
void unloadGameLayer();
const std::string &gameLayerPath() const;
```

### `isTeleporting`, `onTeleported`

Whether a teleport is waiting for its areas

```cpp
bool isTeleporting() const;
void onTeleported(std::function<void(Entity)> listener);
```

### `onLockChanged`

Lock-on changes (GameCamera::lockOn): `target` is the new target, -1 when the camera let go (either entity may have been destroyed by the time it is told)

```cpp
void onLockChanged(std::function<void(Entity follower, Entity target)> listener);
```

### `sceneBounds`

The box that holds the models of an open scene, in the world: what to put in a world file's "bounds". Nothing if the scene is not open or has no model.

```cpp
std::optional<std::pair<glm::vec3, glm::vec3>> sceneBounds(std::string_view path);
```

### `isLoadingScene`

Whether a loadScene or loadSceneAdditive is waiting for its models (or for its turn: they are done in order). The loads streaming does (GameStreaming::start) are not counted: they are in the background by design.

```cpp
bool isLoadingScene() const;
```

### `sceneLoadProgress`

How far the loading is, from 0 to 1: the share of the pending scenes' models that are read (1 when none is loading). The scene's own entities are made in the last frame, in one step, and textures upload as they are first drawn: neither is counted.

```cpp
float sceneLoadProgress();
```

### `activeScene`

The active scene's file, as it was loaded or saved; empty for a scene with no file yet and before any

```cpp
const std::string &activeScene() const;
```

### `getSceneSerializer`

Lets scene files hold game components: include "systems/scene/sceneSerializer.h" and call registerComponent&lt;T>(key) on it. Kept out of this header, so files that include the engine do not compile the JSON library.

```cpp
SceneSerializer &getSceneSerializer();
```

### `registerComponent`

Registers a game component by its fields (see componentRegistry.h): saved in scenes under `name`, editable in the Properties panel and listed in Add Component. Chain .field("speed", &Player::speed) on the result.

```cpp
template <typename T> ComponentBuilder<T> registerComponent(std::string name);
```

### `saveSceneAfter`

Saves the scene after `delaySeconds` of running, with the entities the game created (it is a picture of what the game built); `quitAfter` closes the engine

```cpp
void saveSceneAfter(std::string path, float delaySeconds, bool quitAfter = false);
```

### `uiContext`

The game UI's RmlUi context, for C++ data models: create them before loading the documents that bind to them (ui() has the rest: documents, fonts, menus, the pause menu and the loading screen)

```cpp
Rml::Context *uiContext();
```

### `settings`

The player's options (volumes, window size, graphics...): see engine/playerSettings.h. Saved choices are applied when the game starts, before setup.

```cpp
PlayerSettings &settings();
```

### `quit`

Closes the game at the end of this frame

```cpp
void quit();
```

### `setGameName`

Saved data: progress and settings that stay between runs (see SaveData). The name picks the folder they are kept in, so call setGameName once at start-up ("Game" until then; a project uses its project.json's name). Called in setup, it also applies the player's saved options (settings()) from that game's save, so call it first, before the game's own defaults.

```cpp
void setGameName(std::string_view name);
```

### `setDeterministic`

Repeatable runs for regression tests: fixed 1/60 s frames, seeded randomness, scene switches and texture uploads that do not depend on background threads. Call before the app is set up.

```cpp
void setDeterministic();
```

### `runBenchmark`

Runs with vsync off for `seconds` (after a 1 s warm-up), logs frame-time statistics and closes the engine. With `profile`, the profiler's table (CPU and GPU per stage, averaged over the run) is logged after the statistics.

```cpp
void runBenchmark(float seconds, bool profile = false);
```

### `setProfiling`, `isProfiling`

The frame profiler (foundation/profiler.h): CPU time per engine stage and GPU time per render pass. Off by default, and a shipped game then pays one branch per scope. It also records while the editor's Profiler panel or the performance overlay (F5) is up, whatever this says. `gpu` false times the CPU only: the GPU's times cost some of their own (on macOS close to 0.1 ms a pass), so measure the CPU side without them

```cpp
void setProfiling(bool enabled, bool gpu = true);
bool isProfiling() const;
```

### `profile`

The profile as a tree in drawing order (a row's depth says where it hangs): moving averages in milliseconds and the worst of the last 120 frames; gpuMs is negative where there is no GPU time (not a GPU scope, no timer queries, or the result is not in yet: it comes a few frames after the frame). Empty until a frame was recorded.

```cpp
std::vector<ProfileEntry> profile() const;
```

### `captureScreenshot`

Saves a BMP of the next frame. With a delay, waits that long after start-up; `quitAfter` closes the engine.

```cpp
void captureScreenshot(std::string path, float delaySeconds = 0.0f, bool quitAfter = false);
```

### `CommandLine`

The options every game gets on its command line:

```
--screenshot <file.bmp> [seconds]   save a frame after that long (3 s by default) and quit
--benchmark [seconds]               log frame-time statistics (10 s by default) and quit
--profile                           with --benchmark: also log where the time went (CPU and GPU per stage)
--profile-cpu                       the same with CPU times only (timing the GPU costs time of its own)
--save-scene <file.json> [seconds]  save what the game built (after 0 s by default) and quit
--validation                        have Vulkan's validation layer, where it is installed, check the engine
--deterministic                     fixed 1/60 s frames and seeded randomness, for repeatable runs
--script <file.lua>                 run a Lua script beside the game (onStart, onUpdate, engine.run), e.g. to
                                    drive its menus in a smoke test; a script error is logged like any other
--edit                              open in the editor with the game stopped (Play starts it)
--play                              start the game at once (the default of every game; bin/engine opens in the
                                    editor unless told this, or run unattended)
```

parseCommandLine reads them (no window needed, so bad arguments can be reported first) and leaves the rest, in order, to the game; applyCommandLine acts on them, after initialize() and before run().

```cpp
struct CommandLine {
  std::string screenshotPath;
  float screenshotDelay = 3.0f;
  float benchmarkSeconds = 0.0f;
  bool profile = false;   // --profile or --profile-cpu
  bool profileGpu = true; // not with --profile-cpu
  std::string saveScenePath;
  float saveSceneDelay = 0.0f;
  bool deterministic = false;
  bool noOcclusion = false;   // --no-occlusion: occlusion culling off, to compare
  bool noShaderCache = false; // --no-shader-cache: compile every shader again
  std::string scriptPath;     // --script, absolute
  bool edit = false;          // --edit
  bool play = false;          // --play
  bool noMcp = false;         // --no-mcp
  int mcpPort = 0;            // --mcp-port (0: the project's port, see EngineEditing::startMcp)
  // Nobody is there to press Play: a screenshot, a benchmark, a scripted or deterministic run...
  bool unattended() const {
    return deterministic || benchmarkSeconds > 0.0f || !screenshotPath.empty() || !saveScenePath.empty() ||
           !scriptPath.empty();
  }
  std::vector<std::string> arguments; // everything else, argv[0] left out
};
```

### `parseCommandLine`

With the developer's tools off (developerTools.h: a game exported for players), every argument is the game's

```cpp
static CommandLine parseCommandLine(int argc, char **argv);
```

### `setDeveloperTools`, `developerTools`, `commandLineHelp`, `applyCommandLine`

The editor, the debug keys and the command line options (see developerTools.h): before parseCommandLine

```cpp
static void setDeveloperTools(bool enabled);
static bool developerTools();
static const char *commandLineHelp();
void applyCommandLine(const CommandLine &commandLine);
```

### `setWindowTitle`

```cpp
void setWindowTitle(std::string_view title);
```

### `WindowConfig`

Window and render resolution. Sizes are in window units (what SDL calls the window size: points on a Retina screen, pixels elsewhere); the framebuffer behind the window has pixelDensity times as many pixels.

```cpp
struct WindowConfig {
  int width = 0; // 0 for either: the default size (DEFAULT_SCREEN_WIDTH x HEIGHT, grown on a scaled display)
  int height = 0;
  bool fullscreen = false;
  float renderScale = 1.0f;
};
```

### `configureWindow`

The game's window, as project.json's "window" describes it (see engine/project.h). Call it before initialize() and the window is created at that size, with no visible resize; called later (in setup) it resizes the window. What the player chose or left behind in an earlier run (the pause menu's options, the size and place the window was closed at) still comes after it. Ignored by deterministic runs, which keep a fixed window and render scale.

```cpp
void configureWindow(const WindowConfig &config);
```

### `setWindowSize`, `windowSize`

Resizes the window; the call returns once it has the new size. Does nothing for a size that is not positive. In fullscreen it is the size the window takes when it leaves it.

```cpp
void setWindowSize(int width, int height);
glm::ivec2 windowSize();
```

### `resolutions`

Window sizes that fit the display the window is on (usable area: no taskbar or menu bar, and room for the title bar), smallest first: the common 16:9 sizes (the display's own is what fullscreen is for); on a display smaller than all of them, the window's current size. Never empty.

```cpp
std::vector<glm::ivec2> resolutions();
```

### `setFullscreen`, `isFullscreen`

Borderless fullscreen at the desktop's size; the window comes back at its old size

```cpp
void setFullscreen(bool enabled);
bool isFullscreen();
```

## EntityBuilder

### `withModel`, `withCollision`

Rotation in degrees (applied Y, then X, then Z); unrotated and at full size by default

```cpp
EntityBuilder &withModel(std::string_view modelPath, glm::vec3 position, glm::vec3 rotation = glm::vec3(0.0f),
                           glm::vec3 scale = glm::vec3(1.0f));
EntityBuilder &withCollision(const glm::vec3 &scale, bool isStatic = false);
```

### `withModelCollision`

A Collision box that hugs the model as placed (see GameEntity::fitCollision); needs withModel

```cpp
EntityBuilder &withModelCollision(float fit = 1.0f, bool isStatic = false);
```

### `withComponent`

```cpp
template <typename T, typename... Args> EntityBuilder &withComponent(Args &&...args);
```

### `withTransform`

```cpp
EntityBuilder &withTransform(glm::vec3 position, glm::vec3 rotation = glm::vec3(0.0f),
                               glm::vec3 scale = glm::vec3(1.0f));
```

### `withEmission`, `withSolidColor`

```cpp
EntityBuilder &withEmission(const glm::vec3 &color, float strength);
EntityBuilder &withSolidColor(const glm::vec3 &color);
```

### `withUnlit`

Shown at its color alone: no lights, shadows or reflections (KHR_materials_unlit)

```cpp
EntityBuilder &withUnlit(bool unlit = true);
```

### `withLight`

A light, registered with the light system: Light::directional(...), Light::point(...) or Light::spot(...). The light is placed and aimed by the entity: Light::position and Light::direction are local to its Transform (add withTransform), so a light on a child entity turns with its parent. Light::withRange(...) sets how far a point or spot light reaches.

```cpp
EntityBuilder &withLight(const Light &light);
```

### `withSound`

Plays from the entity's position; see AudioSource for the other settings

```cpp
EntityBuilder &withSound(std::string_view path, bool loop = true, float volume = 1.0f);
```

### `withRigidBody`

A physics body (see RigidBody): its shape fits the model unless a size is given

```cpp
EntityBuilder &withRigidBody(BodyType type, BodyShape shape = BodyShape::Box, float mass = 0.0f);
```

### `withScript`

A Lua script for its behavior (see Script), e.g. withScript("scripts/coin.lua")

```cpp
EntityBuilder &withScript(std::string_view path);
```

### `withAnimation`

Plays a clip of its animated model (see Animator); empty: the first

```cpp
EntityBuilder &withAnimation(std::string_view clip = {}, bool loop = true);
```

### `withCharacter`

A walking character (see CharacterController), the Transform at the capsule's middle

```cpp
EntityBuilder &withCharacter(float radius = 0.35f, float height = 1.8f);
```

### `withParent`

Follows `parent` (see components/parent.h); the position, rotation and scale given to withModel or withTransform are then relative to the parent

```cpp
EntityBuilder &withParent(Entity parent);
```

### `withSocket`

Follows `bone` of `parent`'s skeleton (or of the first animated model below `parent`); the position, rotation and scale given to withModel or withTransform are relative to the bone

```cpp
EntityBuilder &withSocket(Entity parent, std::string_view bone);
```

### `withSkybox`, `build`

A panorama behind the scene (see Skybox); the first one in the scene is drawn

```cpp
EntityBuilder &withSkybox(std::string_view path, float intensity = 1.0f, float rotationDegrees = 0.0f);
Entity build();
```
