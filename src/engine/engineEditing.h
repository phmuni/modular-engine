#pragma once
// What the editor and the engine's tools do to a game that a game does not do to itself: the Editing/Play/Stop modes,
// undo and redo, which scenes have unsaved changes and saving them, the bakes' progress, the debug views and the MCP
// server. Reached as engine.editing(). Games do not need it, and it is not bound to Lua.

#include "components/camera.h"
#include "components/light.h"
#include "components/transform.h"
#include "engine/streamingSystem.h"
#include "foundation/collisionLayers.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/componentRegistry.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/graphicsSettings.h"
#include "systems/scene/sceneSerializer.h"
#include <cstdint>
#include <deque>
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class Engine;
class McpService;

class EngineEditing {
public:
  explicit EngineEditing(Engine &engine);
  ~EngineEditing();

  // Play mode, the editor's Play, Pause and Stop. Running is the default: the app updates as usual. Editing freezes
  // the app and the simulation (time stands still) while the camera and the editor keep working. play() saves every
  // entity and component (game components too) and runs the app from there (Testing); pause() freezes that test
  // (Paused: like Editing, but the saved scene is kept, so edits made there are thrown away by stop()); resume()
  // continues it; stop() puts everything back, calls App::onPlayStopped and returns to Editing. Without a test,
  // pause() freezes a Running game without saving anything (Editing), and resume() unfreezes it. Each takes effect
  // at the start of the next frame.
  enum class PlayMode { Running, Editing, Testing, Paused };

  // Places a child relative to its parent or bone (an entity without one: in the world)
  void setLocalTransform(Entity entity, const Transform &local);

  // Takes the clips GameEntity::addClips gave out again, from every entity of the model (one playing such a clip stops
  // where it cannot find it). False when the file gave it none.
  bool removeAnimationClips(Entity entity, const std::string &file);

  // New flat ground `size` world units across that can go from height/2 below `position` to height/2 above it
  Entity createTerrain(std::string_view name, const glm::vec3 &position, float size = 256.0f, float height = 80.0f,
                       int samples = 257);

  // Takes the Light off an entity and gives it to a new child ("<name> Light") that is where the light was, turned as
  // the entity is, so that it can be moved by itself: it lights as before. The child, or -1 (no Light or Transform, or
  // the editor is testing). One undo step.
  Entity moveLightToChild(Entity entity);

  // Scenes (JSON). Saving writes every entity of the scene (not the ones the game created, see isRuntime) with
  // components that have a serializer; see SceneSerializer.
  //
  // Several scene files can be open at once (additive scenes, as in Unity). Every entity a scene file made, and every
  // one the editor makes, belongs to exactly one open scene; the entities the game creates belong to none (they are
  // not saved). One open scene is the active one: new editor entities (add, duplicate, paste, drop, prefab) go to it,
  // and activeScene/saveScene mean it. A child is always in its parent's scene: parenting an entity under one of
  // another scene moves it (with what is below it) there. Entities of different scenes find each other by name
  // (find), not by file-local links: a parent or a prefab link never crosses scenes.
  //
  // Saves the active scene's entities to `path`, and `path` is its file from then on (Save As); a path that is another
  // open scene's file is refused. Starts an untitled scene when none is open.
  bool saveScene(std::string_view path);

  // Saves one open scene (by the path it was opened or saved with) to its own file
  bool saveOpenScene(std::string_view path);

  // Saves every open scene that has a file; false if one failed or an untitled one (no file) has entities and was
  // skipped
  bool saveAllScenes();

  // Gives a scene file (open or not, an area too) another name, in the same folder. What names it follows: the scenes
  // and worlds under assets/ that list it as an area, and the project.json files. Scripts are left alone: those that
  // have the old name are put in `scripts`. Clears the undo history. False, with the reason in `error`, when the name
  // is not a plain file name or is taken, or while testing or loading. For the editor.
  bool renameScene(std::string_view path, std::string_view name, std::string *error = nullptr,
                   std::vector<std::string> *scripts = nullptr);

  // The editor's World window: the running world as its file says it, its path (assets/worlds/...), and a replacement
  // applied at once (see StreamingSystem::setWorld). Not bound to Lua: the editor is the only user.
  StreamingWorld streamingWorld() const;
  const std::string &streamingWorldPath() const;
  bool setStreamingWorld(const StreamingWorld &world, std::string *error = nullptr);

  // Editor only (the Explorer's pin): a pinned area's scene is kept loaded by streaming until unpinned (see
  // StreamingSystem::pin)
  void pinStreamingArea(std::string_view scene, bool pinned);
  bool isStreamingAreaPinned(std::string_view scene) const;

  // The world a scene file says it streams (see docs/scenes.md, "Streaming"): when the scene becomes the active one,
  // the world starts with the focus entity named there (the active camera when none is named or none has that name).
  // Only the active scene's world streams; no world stops the streaming it started. A scene is named by its file ("" is
  // the untitled one). setSceneWorld is an undoable scene edit that marks the scene dirty and, when the scene is
  // active, applies at once. Editor only (the Scene section and the World window edit it); it is not bound to Lua.
  SceneWorld sceneWorld(std::string_view path) const;
  bool setSceneWorld(std::string_view path, const SceneWorld &world, bool recordUndo = true);

  // Moves the entity and everything below it into an open scene (the editor's drag onto a scene in the Scene
  // Explorer). One that has a parent in another scene is detached first (a child lives in its parent's scene), keeping
  // its place in the world. False if the scene is not open or the entity is in none (the game's own).
  bool moveToScene(Entity entity, std::string_view path);

  // Replaces all entities (of every open scene) with a minimal starting scene (a camera and a directional light) that
  // has no file: the scene path is empty and nothing is unsaved. Takes effect at the end of the frame, like loadScene;
  // the editor's File > New Scene. App::onSceneLoaded is not called (there is no file).
  void newScene();
  // The game components registered with Engine::registerComponent
  const std::deque<ReflectedComponent> &reflectedComponents() const;

  PlayMode playMode() const { return m_playMode; }

  // The app and the clock stand still: the editor edits (Editing, Paused)
  bool isFrozen() const { return m_playMode == PlayMode::Editing || m_playMode == PlayMode::Paused; }

  // A test is under way and owns the scene: it is restored on stop() (Testing, Paused)
  bool isTesting() const { return m_playMode == PlayMode::Testing || m_playMode == PlayMode::Paused; }
  void pause() { m_requestedPlayMode = PlayMode::Paused; }
  void resume() { m_requestedPlayMode = PlayMode::Running; }
  void play() { m_requestedPlayMode = PlayMode::Testing; }
  void stop() { m_requestedPlayMode = PlayMode::Editing; }

  // Undo and redo for the editor: the scene (every entity and component, game components too) is copied before each
  // edit, and undo() / redo() put those copies back at the start of the next frame. A checkpoint covers one edit:
  // beginCheckpoint() copies the scene as it is, endCheckpoint() keeps the copy as an undo step only if the scene
  // changed meanwhile (compared as saved-scene text, see SceneSerializer::fingerprint), so selecting or opening a
  // menu leaves no empty step. A new step clears what could be redone. The last kMaxUndoSteps steps are kept; each
  // is a full copy of the scene, so memory grows with scene size times that.
  // Scripts are not restarted by undo (their Lua state stays; entity scripts follow their components as usual), the
  // viewport camera stays where it is, and the history survives Play and Stop but is not recorded or used while
  // testing. Loading a scene clears it.
  // An edit that writes a prefab file (Apply on a linked prefab, Save as prefab) is one step with the file: undo
  // writes its previous content back (or deletes a file the edit created) and redo writes it again, with the
  // instances following as the scene is restored. Edits made to the file outside the editor in between are lost.
  static constexpr size_t kMaxUndoSteps = 50;
  void beginCheckpoint();
  void endCheckpoint();
  bool hasOpenCheckpoint() const { return m_openCheckpoint != nullptr; }

  // Whether the editor changed the scene since it was last saved or loaded (what an undo step covers; changes the
  // game makes while running do not count)
  // (any open scene; per scene: the overload, and dirtyScenes). A change undone back to what is saved counts as none.
  bool isSceneDirty() const;
  bool isSceneDirty(std::string_view path) const;

  // The files of the open scenes with unsaved changes (an untitled one is "")
  std::vector<std::string> dirtyScenes() const;

  void undo() { m_historyRequest = HistoryRequest::Undo; }
  void redo() { m_historyRequest = HistoryRequest::Redo; }
  bool canUndo() const { return !isTesting() && !m_undoStack.empty(); }
  bool canRedo() const { return !isTesting() && !m_redoStack.empty(); }

  // Numbers of the scene's undo steps, for the editor's asset history (EditorUISystem): every step taken gets the next
  // number, undo and redo keep it, and the counter never goes back (loadScene clears the steps, not the count). The
  // newest undo is the largest number on the undo stack, the next redo the smallest on the redo stack; 0 for none.
  uint64_t undoSequence() const { return m_undoSequence; }
  uint64_t newestUndoSequence() const { return m_undoStack.empty() ? 0 : m_undoStack.back().sequence; }
  uint64_t newestRedoSequence() const { return m_redoStack.empty() ? 0 : m_redoStack.back().sequence; }

  // Drops what could be redone, as a new edit does: the editor calls it when it records an edit the scene history does
  // not hold (an asset edit), so Ctrl+Y never brings back a scene step from before it
  void clearRedo() { m_redoStack.clear(); }

  // Prefabs: an entity and its children saved to a file (the same format as scenes, with the entity at the origin), for
  // spawn to copy
  bool savePrefab(Entity root, std::string_view path);

  // Asked when the window is closed (its close button, Cmd+Q, Alt+F4): true keeps the game running, so the editor can
  // ask about unsaved changes first. Never asked by quit() or in a deterministic run.
  void setQuitGuard(std::function<bool()> guard) { m_quitGuard = std::move(guard); }

  // The editor's MCP server (mcp/mcpService.h), which lets AI assistants (Claude Code, Cursor...) see and edit
  // this engine: http://127.0.0.1:<port>/mcp. applyCommandLine starts it in development builds, except in unattended
  // runs (--deterministic, --screenshot...) and with --no-mcp, on --mcp-port, else the port the project's .mcp.json
  // names (the launcher picks one per project), else 47621 or the next free one. `port` 0: any free port.
  bool startMcp(int port);
  void stopMcp();
  int mcpPort() const; // 0 when not listening

  // Engine::bakeLighting in the background (false: nothing to bake), with lightingBakeProgress() from 0 to 1 meanwhile
  // (-1: none)
  bool startLightingBake();
  void cancelLightingBake();
  float lightingBakeProgress() const;

  // Whether a bake takes this entity's model as one that never moves: as its Model::staticMode says, and when that is
  // Auto, if neither it nor what it hangs from has something that moves it (a script, an animation, a moving body...)
  // and the game did not create it as it ran
  bool isStaticModel(Entity entity);

  // Far models (components/farModel.h): makes the stand-in of one, from what it stands for now, as a file in
  // assets/models/far; save the scene to keep it. bakeFarModel does it before it returns; startFarModelBake in the
  // background (isBakingFarModel meanwhile). Refused while the editor is testing (Play).
  bool bakeFarModel(Entity entity);
  bool startFarModelBake(Entity entity);
  bool isBakingFarModel() const;

  // How the last bake of any kind ended (lighting, cubemaps, a far model), for the editor to say so; once, and nothing
  // when none ended since
  struct BakeReport {
    std::string message;
    bool failed = false;
  };
  std::optional<BakeReport> takeBakeReport() { return std::exchange(m_bakeReport, std::nullopt); }

  // Whether what it stands for changed since
  bool isFarModelStale(Entity entity);

  // What it stands for now: the models a bake would take, in entity order (none while its area is not loaded)
  std::vector<Entity> farModelStandsFor(Entity entity);

  // Gives every light of the open scenes a mode; how many changed
  int setAllLightModes(LightMode mode);

  // Shows the AO alone instead of the image, for tuning in the editor (off by default)
  void setSsaoDebugView(bool enabled);
  bool ssaoDebugView();

  // Shows the SSR result alone (rgb times its confidence) over the view, for tuning in the editor (off by default)
  void setSsrDebugView(bool enabled);
  bool ssrDebugView();

  // Draws the occlusion buffer (the depth image the test uses) in a corner of the view, for finding why a model is or
  // is not culled
  void setOcclusionDebugView(bool enabled);
  bool occlusionDebugView();

  // Colors the scene by how many lights reach each pixel (blue few, red 16 or more), for tuning lights in the editor
  void setLightHeatMap(bool enabled);
  bool lightHeatMap();

private:
  friend class Engine;        // applies what was asked for between frames, and tells when a scene comes or goes
  friend class GameStreaming; // the active scene's world waits for the open checkpoint
  friend class StreamingSystem;

  // Everything a scene is made of, for Play/Stop and the undo history
  struct SceneSnapshot {
    ComponentManager::Snapshot components;
    EntityManager entities;
    CollisionLayers layers;
    Entity activeCamera = -1;
    uint64_t sequence = 0;           // undo history only: the step's number (see undoSequence); it moves with the step
    std::vector<uint32_t> materials; // the models' materials, kept alive while the snapshot exists
    // Undo history only: the prefab files the edit this step covers wrote (Apply). Undo puts their `before` back,
    // redo their `after`.
    std::vector<PrefabFileEdit> files;

    // Move-only (see ComponentManager::Snapshot), so the undo history's vectors move it rather than try to copy
    SceneSnapshot() = default;
    SceneSnapshot(SceneSnapshot &&) = default;
    SceneSnapshot &operator=(SceneSnapshot &&) = default;
    SceneSnapshot(const SceneSnapshot &) = delete;
    SceneSnapshot &operator=(const SceneSnapshot &) = delete;
  };

  struct Checkpoint {
    SceneSnapshot snapshot;
    std::string fingerprint;
  };

  std::optional<BakeReport> m_bakeReport;

  enum class HistoryRequest { Undo, Redo };

  SceneSnapshot captureScene();

  // Replaces the scene with the snapshot's and refreshes what depends on it (camera, lights, render caches, physics)
  // `dropRuntime`: Stop, which leaves out what the game had created before Play
  // `wholeScenes`: Stop, which also brings back which scenes are open and the active one (undo keeps those)
  void restoreScene(SceneSnapshot snapshot, bool dropRuntime = false, bool wholeScenes = false);

  // Writes one open scene to `path` and makes it its file
  bool saveSceneTo(int scene, std::string_view path);

  // Keeps every material a snapshot (Play's, the history's, the open checkpoint's) refers to alive, and counted as
  // used, so changing one in the scene copies it first
  void refreshPinnedMaterials();
  void applyPlayModeRequest();
  void markSceneClean(int scene);
  void refreshDirty() const;
  void markUnmarkedScenes() const;
  void applyHistoryRequest();
  void clearHistory();
  void forgetSavedScenes();

  // The scenes' contents changed outside an undo step: isSceneDirty looks again
  void contentsChanged() { m_dirtyValid = false; }

  Engine &m_engine;
  std::function<bool()> m_quitGuard;
  PlayMode m_playMode = PlayMode::Running;
  std::optional<PlayMode> m_requestedPlayMode;
  std::unique_ptr<SceneSnapshot> m_playSnapshot;
  std::optional<Camera> m_playView; // where the editor was looking from at Play (CameraSystem::editorView)
  std::unique_ptr<Checkpoint> m_openCheckpoint;
  std::unique_ptr<McpService> m_mcp;
  bool m_pendingApplySceneWorld = false;
  uint64_t m_undoSequence = 0;           // the last number given to a step (see undoSequence)
  std::deque<SceneSnapshot> m_undoStack; // oldest first; each is the scene before an edit
  std::vector<SceneSnapshot> m_redoStack;
  std::optional<HistoryRequest> m_historyRequest;
  uint64_t m_editRevision = 0; // counts undo steps made, undone and redone
  // Unsaved changes per open scene (by id): a hash of what its file would hold when it was loaded or saved; a scene
  // is dirty when it holds something else now. Looked at again when m_editRevision moved.
  mutable std::unordered_map<int, size_t> m_savedHash;
  // Scenes streaming loaded with the editor closed: their saved fingerprint (a pass over every entity, a good part of
  // what a load costs) is taken when the editor first asks whether they are dirty
  mutable std::unordered_set<int> m_unmarkedScenes;
  mutable bool m_dirtyValid = false;
  mutable uint64_t m_dirtyRevision = 0;
  mutable std::unordered_set<int> m_dirtyScenes;
  int m_playSlot = 0; // the save slot in use at Play, back at Stop
};
