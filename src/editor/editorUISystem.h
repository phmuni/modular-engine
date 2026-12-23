#pragma once
// ImGui-based editor UI: scene explorer, properties panel, and entity creation.

#include "components/light.h"
#include "components/transform.h"
#include "editor/animatorDocument.h"
#include "editor/assetBrowser.h"
#include "editor/assetHistory.h"
#include "editor/scatterBrush.h"
#include "editor/shaderGraphView.h"
#include "editor/terrainBrush.h"
#include "engine/streamingSystem.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "foundation/profiler.h"
#include "rendering/materialPreview.h"
#include "rendering/resources/textureSets.h"
#include "rendering/viewRect.h"
#include <SDL3/SDL.h>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui/imgui.h>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

class EntityManager;
class SystemManager;
class ComponentManager;
class Engine;
class SceneSystem;
class SceneSerializer;
class ResourceSystem;
class RenderSystem;
using Entity = int;

// Opens a file with the program the system uses for its type (scripts: the editor for .lua files)
void openInEditor(const std::string &path);

class EditorUISystem : public BaseSystem {
public:
  // The primary selection: the one clicked last, shown in the Properties panel (-1: nothing selected). The whole
  // selection is selection(), the primary last.
  Entity selectedEntity = -1;
  bool m_renderUI = false;

  const std::vector<Entity> &selection() const { return m_selection; }
  // The group a Far Model made from the Create menu goes into: the selected entity when it has children, else the one
  // it hangs from (-1: none, or not one entity selected)
  Entity farModelGroupForSelection(Engine &engine, SystemManager &systemManager) const;
  bool farModelGroupAllowed(Engine &engine, Entity group) const;
  // The scene list's search text ("wheel", "t:Light", "tag:enemy"); empty shows the whole tree
  void setSceneFilter(const std::string &text);
  bool isSelected(Entity entity) const;
  // Drops the entities that no longer exist (after undo, Stop or loading a scene)
  void pruneSelection(const EntityManager &entityManager);

  EditorUISystem(SDL_Window *window, SDL_GLContext glContext);

  void beginFrame(Engine &engine);
  void update(SystemManager &systemManager);
  void render(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
              ComponentManager &componentManager);
  void endFrame();

  // The game view: where the game is drawn in the window. With the editor open it is the content of the docked "Game"
  // panel (updated by beginFrame); closed, or maximized (Shift+Space, Tab), it is the whole window.
  // gameViewRect(): x, y, width, height in window units (what ImGui and mouse events use);
  // gameViewPixels(): the same in framebuffer pixels, `active` only while it is not the whole window.
  glm::vec4 gameViewRect() const { return m_viewRect; }
  const ViewRect &gameViewPixels() const { return m_viewPixels; }
  // Settings > Debug views > Show hitboxes: every Hitbox's capsule, and what a sweep covered, drawn over the game view
  bool showHitboxes() const { return m_showHitboxes; }
  void setShowHitboxes(bool shown) { m_showHitboxes = shown; }
  // Settings > Debug views > Show audio occlusion: rays from the listener to spatial sounds and their wall hits
  bool showAudioOcclusion() const { return m_showAudioOcclusion; }
  void setShowAudioOcclusion(bool shown) { m_showAudioOcclusion = shown; }
  // Settings > Debug views > Show spring bones: simulated bone chains and their colliders
  bool showSpringBones() const { return m_showSpringBones; }
  void setShowSpringBones(bool shown) { m_showSpringBones = shown; }
  // Settings > Debug views > Show ragdolls: each ragdoll's capsules (the selected model's bones, the limp ones' bodies)
  bool showRagdolls() const { return m_showRagdolls; }
  void setShowRagdolls(bool shown) { m_showRagdolls = shown; }
  // The mouse is over the game view (nothing in front of it), or a press that began there is still held
  bool gameHasMouse() const { return m_gameMouse && !m_altPicking; }
  // The gizmo bar's "Align to surface": dragging an object by its body, and the gizmo's center, slide it over surfaces
  // Where a new Decal goes: on the surface in the middle of the view, or some way ahead of the camera with none near
  static Transform newDecalPlace(Engine &engine);
  // A new entity put on a surface through `point` facing `normal`, as Align to surface rests what it drags: tipped with
  // the surface when the Scatter tab's "Lean with the surface" is on (a character never is), then out along the normal
  // until its bounds (hierarchyBounds) touch the surface
  void restOnSurface(Engine &engine, Entity entity, const glm::vec3 &point, const glm::vec3 &normal);
  void setAlignToSurface(bool enabled) { m_gizmoAlign = enabled; }
  // Save as Prefab: the dialog (opened for `entity`, its name suggested from the entity's) and what its Save does,
  // writing `file` (a plain name, as sceneFiles::fileName gives) in assets/prefabs and linking the entity to it, unless
  // it is a part of another instance (then only written). False if it could not be written
  static constexpr const char *kPrefabFolder = "../assets/prefabs/";
  void openSavePrefab(Engine &engine, Entity entity);
  bool savePrefabAs(Engine &engine, Entity entity, const std::string &file);
  std::string savePrefabName() const { return m_savePrefabDialog.name; }
  bool alignsToSurface() const { return m_gizmoAlign; }
  // The gizmo bar's "Solid": moving, turning and resizing stop against other models
  void setGizmoSolid(bool enabled) { m_gizmoSolid = enabled; }
  // The Scatter tab of the Terrain window (editor/scatterTool.cpp): a brush that spreads models and prefabs (trees,
  // rocks) over the surfaces under it. With `painting` on, a drag in the view adds instances, Shift+drag removes them;
  // each stroke is one undo step. Instances go under an entity named "Scatter" (tag "scatter") of the active scene.
  struct Scatter {
    bool painting = false;
    std::vector<std::string> assets; // relative to assets/ ("models/rock.glb", "prefabs/tree.json"), picked at random
    scatterBrush::Settings settings;
    // Models and prefabs dropped in the view or made from the Create menu lean with the surface they land on (off:
    // they stand upright on it)
    bool leanPlaced = true;
  };
  Scatter &scatter() { return m_scatter; }
  struct TerrainTool {
    terrainBrush::Tool tool = terrainBrush::Tool::None;
    float radius = 10.0f; // world units
    float strength = 0.5f;
    int layer = 1;
  };
  TerrainTool &terrainTool() { return m_terrainTool; }
  // The Terrain window (View > Terrain; editor/terrainTool.cpp): shows it, at the tab
  enum class TerrainTab { Sculpt, Paint, Scatter };
  void showTerrainWindow(TerrainTab tab);
  TerrainTab terrainTab() const { return m_terrainTab; }
  // The gizmo bar's Resize tool (T): a handle on each face of the selection
  // The size of the editor's interface (1: 100%), as the UI scale slider sets it; 0 follows the display
  void setUiScale(float scale) { m_uiScaleUser = scale; }
  void setResizeTool() { m_gizmoOperation = GizmoOperation::Resize; }
  // The Game panel is the window ImGui has focused
  bool gameFocused() const { return m_gameFocused; }
  // Maximized: the panels are hidden and the game view fills the window, the editor staying on (toolbar, gizmo,
  // selection). The docked layout is kept and comes back as it was.
  bool isMaximized() const { return m_panelsHidden; }
  void setMaximized(bool maximized) { m_panelsHidden = maximized; }
  // Maximize when Play starts and restore at Stop (kept in imgui.ini, unlike the maximized state)
  bool maximizeOnPlay() const { return m_maximizeOnPlay; }
  void setMaximizeOnPlay(bool enabled) { m_maximizeOnPlay = enabled; }
  // Puts the docked layout back to the default one, at the next frame
  void toggleMaximized();
  void resetLayout() { m_resetLayout = true; }

  // The scene menu (File in the menu bar; editor/editorScenes.cpp). A request that would lose unsaved changes asks
  // first. None of them does anything while a test is running: the play snapshot owns the scene then.
  // New and Open replace every open scene; Add opens one more next to them (nothing is lost, so nothing is asked);
  // Unload closes one open scene, asking first if it has unsaved changes.
  struct SceneAction {
    enum class Kind { None, New, Open, Add, Unload } kind = Kind::None;
    std::string path; // relative to the executable, as scene lists write it
  };
  void requestScene(Engine &engine, SceneAction::Kind kind, const std::string &path = std::string());
  // The engine's quit guard: with something unsaved (and Quit not chosen yet) opens the "Quit without saving?" question
  // and returns true, so the window stays open
  bool askBeforeQuit(Engine &engine);
  bool quitPromptOpen() const { return m_quitPrompt; }
  // Save writes every scene with unsaved changes to its file, and the active one always; an active scene without a
  // file opens Save As
  void requestSave(Engine &engine);
  void openSaveAs() { m_saveAsRequest = true; }
  void requestSaveAs(Engine &engine); // File > Save As and Ctrl+Shift+S
  // Writes assets/scenes/<name>.json (see sceneFiles::fileName); false, with the reason in `error`, when the name is
  // not a plain file name or the write fails. The file is overwritten: the dialog asks before.
  bool saveSceneAs(Engine &engine, const std::string &name, std::string *error = nullptr);
  // Saves the active scene under another name in its folder, and goes on with that copy; false if the name is taken
  bool duplicateScene(Engine &engine, const std::string &name, std::string *error = nullptr);
  // The dialog that asks for the new name of a scene (or an area), or of the copy of the active scene
  void openRenameScene(const std::string &path) { m_nameDialog = {path, false, true, {}}; }
  void openDuplicateScene(const std::string &path) { m_nameDialog = {path, true, true, {}}; }
  bool isNamingScene() const { return !m_nameDialog.path.empty(); }
  // Takes an area out of the active scene and unloads it (asking about unsaved changes first). Its file stays.
  void deleteArea(Engine &engine, const std::string &scene);
  // The last scenes opened or saved, newest first (kept in imgui.ini)
  const std::vector<std::string> &recentScenes() const { return m_recentScenes; }
  void rememberScene(const std::string &path);
  bool hasPendingSceneAction() const { return m_pendingScene.kind != SceneAction::Kind::None; }

  // The Profiler panel is open (it records only while it is)
  bool profilerShown() const { return m_renderUI && m_showProfiler; }
  // The horizontal XZ ground grid (y = 0), shown only while editing
  bool editorGridShown() const { return m_renderUI && m_showEditorGrid; }
  bool m_showEditorGrid = true;
  // The Animator window (editor/animatorWindow.cpp): opens a state machine file in it (asks first about unsaved edits
  // of the file shown); `preview` is the entity whose machine the canvas follows (-1 none)
  void openAnimator(const std::string &asset, Entity preview);
  void toggleAnimator(); // View > Animator: closes it (asking first about unsaved edits) or shows it
  bool animatorShown() const { return m_showAnimator; }
  // The window's view state (the tests select a state or a transition through it) and whether the Animator has the keys
  // (Delete, Ctrl+C...): the editor's own shortcuts leave them alone then
  AnimatorView &animatorView() { return m_animatorView; }
  // Neither reads nor writes imgui.ini (deterministic runs): the default layout, scale and an empty recent list
  void keepSettingsInMemory();
  const AnimatorDocument &animatorDocument() const { return m_animator; }
  bool animatorOwnsKeys() const { return m_animatorKeys; }
  // The Shader Graph window (editor/shaderGraphWindow.cpp): opens a .shadergraph.json in it (asking first about unsaved
  // edits of the one shown). Edits run live in the scene (ResourceSystem::previewCustomShader) until the window closes.
  void openShaderGraph(Engine &engine, const std::string &asset);
  void closeShaderGraph(Engine &engine); // drops unsaved edits: the scene goes back to the file
  bool saveShaderGraph(Engine &engine);
  bool shaderGraphShown() const { return m_showShaderGraph; }
  ShaderGraphView &shaderGraphView() { return m_shaderGraph; }
  // A new graph file in `folder` (relative to the assets), "New Shader Graph.shadergraph.json" or a free name like it;
  // its asset path, or "" when it could not be written
  static std::string createShaderGraphFile(const std::string &folder);
  void setSelection(std::vector<Entity> entities);
  // The handles of the selected entity's Nav Link in place of its gizmo ("Edit in viewport"), on its far end or its
  // start
  void editNavLink(bool on, bool farEnd = true) {
    m_navLinkEdit = on;
    m_navLinkFarEnd = farEnd;
  }
  // Gives every selected light a mode (Light::mode)
  void setSelectedLightModes(ComponentManager &componentManager, LightMode mode);
  void selectOnly(Entity entity);
  // What the Explorer's Environment row holds: the active scene's roots that are only a sky or a sun (a Skybox or a
  // directional Light, no Model, no children), in creation order. A group the list makes: nothing is saved for it.
  // `hasChildren`, when given, answers for the TransformSystem (the Explorer has the children of the frame at hand).
  static std::vector<Entity> environmentGroup(Engine &engine, const std::function<bool(Entity)> &hasChildren = nullptr);
  // Ctrl+D: copies of the selection, each in its original's scene (public for the tests)
  void duplicateSelected(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // Whether the Explorer may parent `child` to `parent` (-1: none); says why not in the status bar
  bool reparentAllowed(Engine &engine, Entity child, Entity parent);
  // The scene selected in the Scene Explorer (its id; -1 none, sceneSelection.cpp). Selecting a scene clears the entity
  // selection and the reverse. The Properties panel then shows the scene's section, and the gizmo moves the scene.
  void selectScene(int sceneId);
  // Loads an area's scene and pins it (streaming keeps it loaded until unpinned): the Explorer's double click and menu
  void loadAndPinArea(Engine &engine, const std::string &scene);
  void setAreaPinned(Engine &engine, const std::string &scene, bool pinned);
  int selectedScene() const { return m_selectedSceneId; }
  // Moves the scene's root entities by `change`, a rigid transform in the world (children follow through their parent).
  // What the scene gizmo applies each drag frame; one undo step per drag (the gizmo's checkpoint).
  void moveSceneRoots(Engine &engine, ComponentManager &componentManager, int sceneId, const glm::mat4 &change);
  // Moves the active scene's area `index` by `step`: its box and, when its scene is open, that scene's roots with it
  // (what the area's move gizmo does each drag frame; Alt+drag moves the box alone). Returns whether the content moved.
  bool moveAreaWithContent(Engine &engine, ComponentManager &componentManager, int index, const glm::vec3 &step);
  // Areas with autoBounds follow their scene (once a frame, no undo step of their own).
  void updateAutoBounds(Engine &engine);
  // Moves an entity (and its subtree) to another open scene/layer with editor status messages (D5/D6).
  bool moveEntityToScene(Engine &engine, Entity entity, const std::string &targetPath);
  // Creates a new in-memory area under the active scene (written to disk when the parent scene is saved).
  bool createNewArea(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void setStatus(const std::string &message, bool isError = false);
  const std::string &statusMessage() const { return m_statusMessage; }
  // Applies a material file dropped on a model in the view (allParts = Shift held: every part)
  static bool applyMaterialDrop(Engine &engine, Entity entity, int submesh, const std::string &path, bool allParts);
  // Writes a part's current material to a new file under `folder` (default "materials") and assigns that file to the
  // part (scene edit with checkpoint). Returns the written path (asset-relative when under assets/), or "" on failure.
  static std::string savePartAsMaterialFile(Engine &engine, Entity entity, int part, const std::string &name,
                                            const std::string &folder = "materials");

  // Feeds the performance overlay: the whole frame, and the part spent in update + render before the buffer swap
  void recordFrame(float frameSeconds, float workSeconds);

  // The fields of a Skybox's volumetric fog
  static void drawVolumetricFog(struct VolumetricFog &fog);
  // A "..." button beside a path's field, which opens a file dialog and writes what was picked into `buf`
  static void pickFileButton(const char *id, char *buf, int bufSize, SDL_Window *window,
                             const SDL_DialogFileFilter *filters = nullptr, int nfilters = 0);

private:
  bool m_showStats = false;

  // Selection: a set with a primary. Everything that changes it goes through these, which keep selectedEntity the
  // last of m_selection.
  std::vector<Entity> m_selection;
  Entity m_selectionAnchor = -1; // where a Shift+click range starts: the entity last clicked without Shift
  void toggleSelected(Entity entity);
  // The selected entities that have no selected ancestor: what moves, duplicates and deletes (the rest follow them)
  std::vector<Entity> selectionRoots(ComponentManager &componentManager) const;
  // A click on a row of a list shown in `order`: Ctrl/Cmd toggles, Shift selects from the anchor, plain selects it
  // alone (or, with `toggleOff`, clears it when it already is the only one)
  void clickInList(Entity entity, const std::vector<Entity> &order, bool toggleOff);
  // Dragging a box in empty space of the view selects the models inside it
  struct Marquee {
    bool active = false;   // pressed on empty space
    bool dragging = false; // moved far enough to be a box
    glm::vec2 start{0.0f};
  } m_marquee;
  void updateMarquee(SystemManager &systemManager, ComponentManager &componentManager);

  // Interface scale. Automatic (from the display: 1 on macOS, the content scale on Windows) until the user picks
  // one in Settings (0 = automatic); kept in imgui.ini. Panels and fonts are drawn at it, and the fonts at the
  // framebuffer's pixel density too, so they stay sharp on high density screens.
  static constexpr float kMinUiScale = 0.75f, kMaxUiScale = 2.0f;
  SDL_Window *m_window = nullptr;
  float m_uiScaleUser = 0.0f;
  float m_uiScale = 1.0f; // the one in effect, in window units
  float m_appliedScale = 0.0f;
  float m_appliedDensity = 0.0f;
  void applyUiScale();
  void registerSettings();
  // Layout, all from the window's size and the scale
  float panelWidth(float base) const;
  float ui(float size) const { return size * m_uiScale; }
  bool m_panelsHidden = false; // maximized: only the view, the toolbar and the gizmo, the editor stays on (Tab)
  bool m_resetLayout = false;  // build the default docked layout again, at the next frame
  bool m_maximizeOnPlay = false;
  bool m_maximizedByPlay = false; // Play maximized the view, so Stop restores it
  bool m_wasPlaying = false;      // the game was in play mode last frame, to see Play and Stop
  // Docking: the panels around the Game panel. beginFrame submits the dock space and the Game panel first, so the
  // frame's game view is known before the scene is drawn.
  void beginDockSpace(Engine &engine);
  void followPlayMode(bool playing);
  void buildDefaultLayout(ImGuiID dockSpace, float width, float height);
  bool m_docked = false;      // the editor is open with its panels: the game view is the Game panel
  bool m_layoutBuilt = false; // a docked layout exists (saved or built), to be kept alive while it is not shown
  glm::vec4 m_viewRect{0.0f}; // see gameViewRect()
  ViewRect m_viewPixels;
  bool m_gameMouse = false;
  // Clicks and drags in the view: the editor's (select, box select, gizmo, resize handles) while editing or paused, the
  // game's while it plays, except with Alt held, which picks without the game seeing the click
  bool m_viewForEditor = true;
  bool m_altPicking = false; // playing with Alt held: the view's clicks are kept from the game
  bool m_gameFocused = false;
  bool m_gameHovered = false;
  glm::vec4 m_lastGameRect{0.0f}; // the Game panel's last visible rectangle (window units)
  // The view's corner and size as ImGui draws (window units), the window's own when not docked
  ImVec2 viewPos() const { return ImVec2(m_viewRect.x, m_viewRect.y); }
  ImVec2 viewSize() const { return ImVec2(m_viewRect.z, m_viewRect.w); }
  // The mouse measured from the view's corner, as Engine::screenRay and pickModel take it (window units)
  glm::vec2 viewMouse() const {
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    return glm::vec2(mouse.x - m_viewRect.x, mouse.y - m_viewRect.y);
  }
  // A point in ImGui's window units to the view's normalized device coordinates (y up), and the reverse
  glm::vec2 toNdc(const ImVec2 &point) const {
    return glm::vec2((point.x - m_viewRect.x) / m_viewRect.z * 2.0f - 1.0f,
                     1.0f - (point.y - m_viewRect.y) / m_viewRect.w * 2.0f);
  }
  ImVec2 fromClip(const glm::vec4 &clip) const {
    return ImVec2(m_viewRect.x + (clip.x / clip.w * 0.5f + 0.5f) * m_viewRect.z,
                  m_viewRect.y + (0.5f - clip.y / clip.w * 0.5f) * m_viewRect.w);
  }
  // The panels have the mouse: over one, or dragging in one (the view, an ImGui window too, does not count)
  bool mouseOnPanels() const;
  bool m_wasShown = false;        // the debug UI was on last frame
  bool m_lockBeforeShown = false; // the cursor lock the game had when the debug UI came up
  // The hint over the view about flying the camera
  void renderViewportHint(SystemManager &systemManager);

  // Gizmo on the primary selection: move (W), rotate (E) or scale (R), in world or local axes, optionally snapped.
  // It acts on one entity (m_gizmoEntity: the primary, or its topmost selected ancestor); what it does to that
  // entity's transform is then done to the rest of the selection around it, so they move, turn and scale together.
  enum class GizmoOperation { Move, Rotate, Scale, Resize };
  GizmoOperation m_gizmoOperation = GizmoOperation::Move;
  Entity m_gizmoEntity = -1;
  bool m_gizmoLocal = false;
  bool m_gizmoSnap = false;
  // Solid: the gizmo does not push the entity into other models (it stops against them and slides along them)
  bool m_gizmoSolid = false;
  // The box of an entity and everything below it, in its own frame before its scale: its model, its descendants'
  // models and (withCapsule) its CharacterController's capsule. False when there is none of those.
  bool hierarchyBounds(SystemManager &systemManager, ComponentManager &componentManager, Entity root,
                       glm::vec3 &boundsMin, glm::vec3 &boundsMax, bool withCapsule = true) const;
  // Where the entity goes when scaled to newScale with one point of its own frame (before scale) kept in place
  glm::vec3 oneSidedScalePosition(SystemManager &systemManager, const Transform &transform, const glm::vec3 &newScale,
                                  const glm::vec3 &fixedPoint) const;

  // Resize (T): a handle on each face of the model; dragging one moves that face alone, the opposite one stays
  struct ResizeDrag {
    int axis = -1;                   // the entity's own axis of the face being dragged, -1 when none
    float side = 1.0f;               // +1: the face at the high end of that axis, -1: the low end
    Transform start;                 // the transform when the drag began
    glm::vec3 faceStart;             // the face's center then, world space
    glm::vec3 direction;             // the face's outward normal, world space
    float applied = 0.0f;            // how far the face has moved so far (world units, outward)
    glm::vec3 low{0.0f}, high{0.0f}; // the box resized (its models, hierarchyBounds) when the drag began
  } m_resize;
  bool m_resizeHovered = false; // the cursor is on a handle this frame (a click there drags, not selects)
  void renderResizeHandles(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                           const glm::mat4 &view, const glm::mat4 &projection);
  // The transform with the dragged face moved `offset` outward from where it started
  Transform resizedTransform(SystemManager &systemManager, float offset) const;
  // Align to surface: the move gizmo drags the entity over surfaces under the cursor, tilted to their slope
  // The entity's rotation and angles when the gizmo drag started: snapped rotations are measured from it
  glm::quat m_dragStartRotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 m_dragStartAngles{0.0f};
  glm::quat m_dragRotation{1.0f, 0.0f, 0.0f, 0.0f}; // the rotate gizmo's unsnapped rotation during the drag
  // On by default: dragging an object by its body rests it on what is under the cursor (off, it moves on the screen
  // plane through the grabbed spot, and a drag down and towards the camera would take it through the floor)
  bool m_gizmoAlign = true;
  bool m_gizmoAlignTilt = true; // Align to surface: tilt the entity to the slope (else it keeps its rotation)
  float m_alignHeading = 0.0f;  // degrees around +Y, from when the drag started; R adds 90 in Tilt mode
  // The rotation the entity keeps without Tilt: from when the drag started, turned by R and T
  glm::quat m_alignRotation{1.0f, 0.0f, 0.0f, 0.0f};
  bool m_alignTurned = false; // R or T changed m_alignRotation during this drag
  // The surface the cursor points at, and whether the gizmo's center is held on the cursor over it (decided when the
  // cursor comes onto it: true when the held center is over it then; else the entity follows the spot pointed at)
  Entity m_alignSurface = -1;
  bool m_alignHeld = false;
  // Places the selected entity on the surface under the cursor; false if there is none. With `snapped`, its place on
  // the surface goes to the grid of the model under it (0.5 units along the surface) and its heading to 15 degrees.
  // The rotate gizmo's result with Snap on, as angles: on the 15 degree steps when the turn changed one angle, else
  // the turn itself in 15 degree steps from where the drag started
  glm::vec3 snappedRotation(const glm::quat &dragged) const;
  // `grab`: the point of the entity held under the cursor, an offset from its origin in its own frame (zero: the
  // origin)
  bool alignToSurface(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                      bool snapped, const glm::vec3 &grab = glm::vec3(0.0f));
  // Dragging by the body (Move, whatever the Align toggle says): pressing on a model and dragging it keeps the grabbed
  // point under the cursor (not the entity's center, which for a tall one is far from the floor it should rest on)
  struct BodyGrab {
    bool pending = false;   // pressed on a model; a drag past a few pixels starts the grab
    bool active = false;    // dragging
    bool fresh = false;     // the first frame of the drag: the grab point is taken from the entity as it is
    Entity collapseTo = -1; // released without a drag, the selection becomes this one (a click on a selected one)
    glm::vec2 start{0.0f};  // where the press was (window units)
    glm::vec3 point{0.0f};  // the spot pressed, world space; then the grabbed point as last placed
    glm::vec3 local{0.0f};  // the grab: the pressed spot from the entity's origin, in its own frame
  } m_bodyGrab;
  struct ClickPick {
    Entity root = -1;     // the top of the hierarchy of the model clicked
    Entity selected = -1; // the deepest of the model and its parents that is selected (-1: none)
    Entity next = -1;     // one level under `selected` towards the model (the model when it is selected); else root
  };
  ClickPick clickPick(Engine &engine, Entity hit) const;
  // Starts, ends and cancels the body grab from the mouse; begins the undo step of a drag
  void updateBodyGrab(Engine &engine);
  // Without a surface under the cursor: the grabbed point follows the cursor on the plane facing the camera
  // The grabbed spot onto the cursor's ray, on the plane through it facing the camera, or with `level` the horizontal
  // one (it stays put when the ray does not meet that in front); `snapped` puts it on the Snap grid
  // `point` is the grabbed spot now (world), `local` the same in the entity's own frame
  void moveGrabFreely(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                      const glm::vec3 &point, const glm::vec3 &local, bool level = false, bool snapped = false);
  // Applies a gizmo change to the transform: as is, or kept out of other models when m_gizmoSolid is on
  // Returns false when Solid refused a rotation or scale
  bool applyGizmoChange(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                        const Transform &wanted, bool translating);
  void renderGizmo(SystemManager &systemManager, ComponentManager &componentManager);
  void renderGizmoOn(SystemManager &systemManager, ComponentManager &componentManager);
  // Carries the change that took `before` to `after` (the gizmo entity's transform) over to the other selected roots
  void followGizmo(SystemManager &systemManager, ComponentManager &componentManager, const Transform &before,
                   const Transform &after);
  bool m_gizmoShown = false; // drawn this frame, so ImGuizmo::IsOver means something

  // Clicking a model in the scene selects it, clicking empty space clears the selection (debug UI shown, cursor
  // unlocked, not over a panel or the gizmo). The selected model's box is outlined.
  void handleClickSelection(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void drawSelectionBoxes(SystemManager &systemManager, ComponentManager &componentManager);
  void drawDecalBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  void drawDecal(Engine &engine, struct Decal &decal);
  void drawProbeBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  // The Cubemap section of the Properties panel (its fields, whether the baked file is up to date, Bake)
  void drawCubemap(Engine &engine, Entity entity, struct Cubemap &probe);
  void drawLightProbeVolume(Engine &engine, Entity entity, struct LightProbeVolume &volume);
  void drawFarModel(Engine &engine, Entity entity, struct FarModel &far);
  void createFarModel(Engine &engine, SystemManager &systemManager, Entity group, const std::string &scenePath);
  std::vector<Entity> m_farModelHighlight;
  std::unique_ptr<MaterialPreview> m_materialPreview; // made the first time a preview is shown
  // A material's preview image (`side` across, flipped the right way); hovering it shows it larger. Nothing while the
  // first one is drawn.
  void materialPreviewImage(uint32_t materialHandle,
                            float side); // models outlined this frame (the Far Model section's count is hovered)
  void drawLightmap(Engine &engine, Entity entity, struct Lightmap &lightmap);
  // The end of both sections: whether it is baked, and the button
  void drawBakedStatus(Engine &engine, Entity entity, const std::string &bakedPath);
  // A selected light probe volume's box and points
  void drawLightProbeGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  // A selected joint over the scene: its anchor, axis, limits (an arc for a hinge) and the line to what it holds on to
  void drawJointGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  // A selected light over the scene: a dot where it is, and for a directional or spot light an arrow along its world
  // direction (the entity's rotation turns it); a spot light also gets its cone
  void drawLightGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  // The Joint section of the Properties panel (type, target, anchor, limits, motor, spring)
  void drawJoint(Engine &engine, Entity entity, struct Joint &joint);
  void drawBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity, unsigned color,
               float thickness);
  // The navigation map's walkable cells and the last path found, over the scene (Settings: Show navigation)
  void drawNavigation(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  bool m_showNavigation = false;
  // Each streaming area's box, colored by its state (Settings: Show streaming areas)
  void drawStreaming(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void drawOcclusionBuffer(SystemManager &systemManager);
  void drawAgents(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // Each Hitbox's capsule, and the volume its last sweep covered while a swing is active (Settings: Show hitboxes)
  void drawHitboxes(SystemManager &systemManager, ComponentManager &componentManager);
  // Listener-to-sound rays and wall hit markers for spatial audio voices (Settings: Show audio occlusion)
  void drawAudioOcclusion(SystemManager &systemManager, ComponentManager &componentManager);
  // Every ReverbZone's sphere, or only the one on `only` (the selection) when it is not -1
  void drawReverbZones(SystemManager &systemManager, ComponentManager &componentManager, Entity only);
  bool m_showAudioOcclusion = false;
  // Each SpringBones' simulated chains and sphere/capsule colliders (Settings: Show spring bones)
  void drawSpringBones(SystemManager &systemManager, ComponentManager &componentManager);
  bool m_showSpringBones = false;
  // The Ragdoll section of the Properties panel and the Show ragdolls debug view (editor/ragdollEditor.cpp)
  void drawRagdollSection(Engine &engine, Entity entity);
  void drawRagdolls(SystemManager &systemManager, ComponentManager &componentManager);
  bool m_showRagdolls = false;
  std::string m_ragdollBone; // the bone of the selected model's ragdoll being edited, by name ("" none)
  std::unordered_set<std::string> m_ragdollDirty;  // ragdoll files (see ragdollKey) with edits not saved yet
  std::unordered_set<std::string> m_materialDirty; // material files edited in the inspector and not saved yet
  // Closing the window with unsaved changes: the question is open, or was answered with Quit
  bool m_quitGuardSet = false;
  bool m_quitPrompt = false;
  bool m_quitConfirmed = false;
  // What closing now would lose: every scene, material file, ragdoll file and animator with changes not saved
  std::vector<std::string> unsavedChanges(Engine &engine) const;
  void renderQuitDialog(Engine &engine);
  std::vector<std::string> m_shaderChoices; // the .glsl files, listed when the Shader list opens
  std::string m_ragdollError;               // why the last Save failed
  // The selected scene area's box gizmo (editor/worldEditor.cpp)
  void renderWorldAreaGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // Undo of the asset edits (ragdoll files, Animator window; editor/assetHistory.h). Ctrl+Z and the Undo button undo
  // whichever of them and the scene's is newer; Redo the same. Undoing an asset edit does not touch its file.
  AssetHistory m_assetHistory;
  void commitAssetEdit(Engine &engine);
  void undoOrRedo(Engine &engine, bool redo);
  void applyAssetStep(Engine &engine, const AssetHistory::Step &step, bool undo);
  // The Animator window (View > Animator; editor/animatorWindow.cpp): a state machine file as a node graph, edited in
  // place and saved to it (editor/animatorDocument.h). Its edits are asset steps of kind "animator" (Ctrl+Z).
  void renderAnimatorWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderAnimatorToolbar(struct AnimatorFrame &frame);
  void keepAnimatorBefore(); // the document as it is, for the undo step of the next change
  void beginAnimatorStep();  // when this frame changed it
  void requestAnimatorClose();
  void syncAnimatorGraph(Engine &engine); // the running machines take each valid edit (the file's name is the key)
  void renderShaderGraphWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderShaderGraphCanvas(Engine &engine);
  void renderShaderGraphSidebar(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderShaderGraphDialogs(Engine &engine);
  void sendShaderGraphPreview(Engine &engine, bool now);
  bool loadShaderGraph(Engine &engine, const std::string &asset);
  bool m_showShaderGraph = false;
  bool m_shaderGraphKeys = false;  // the canvas has the keyboard (Delete): the editor's own shortcuts leave it alone
  bool m_shaderGraphFocus = false; // bring the window to the front on its next draw
  ShaderGraphView m_shaderGraph;
  bool m_showAnimator = false;
  AnimatorDocument m_animator;
  AnimatorView m_animatorView;
  enum class AnimatorAsk { None, Close, Open, Invalid };
  AnimatorAsk m_animatorAsk = AnimatorAsk::None; // a question the window asks (unsaved edits, an invalid save)
  std::string m_animatorNext;                    // the file an Open asked for
  Entity m_animatorNextPreview = -1;
  std::string m_animatorError;                // why the last edit, save or open was refused
  void renderAnimatorDialogs(Engine &engine); // the unsaved-changes and invalid-save questions (drawn even when hidden)
  bool m_animatorKeys = false;                // the canvas or the window has the keyboard (see animatorOwnsKeys)
  nlohmann::ordered_json m_animatorBefore;    // the document as the last undo step saw it (copied only on change)
  bool m_animatorBeforeDirty = false;
  int m_animatorSnapRevision = -1;    // the document revision m_animatorBefore was taken at
  std::string m_animatorInvalid;      // what is wrong with the file ("" when it loads), see validate()
  int m_animatorInvalidRevision = -1; // the graph revision m_animatorInvalid was worked out at
  int m_animatorLiveRevision = -1;    // the graph revision the running machines were last given
  int m_animatorFocus = 0;
  bool m_animatorWasOpen = false;
  // Edit in viewport (the Joint section; editor/jointEditor.cpp): the joint's handles replace the entity's gizmo
  bool m_jointEdit = false;
  enum class JointHandle { Anchor, TargetAnchor, Axis };
  JointHandle m_jointHandle = JointHandle::Anchor;
  bool jointEditActive(Engine &engine, ComponentManager &componentManager);
  void renderJointGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // The same for a Nav Link's ends (editor/navLinkEditor.cpp)
  bool m_navLinkEdit = false;
  bool m_navLinkFarEnd = true;
  bool navLinkEditActive(Engine &engine, ComponentManager &componentManager);
  void renderNavLinkGizmo(SystemManager &systemManager, ComponentManager &componentManager);
  // Every NavLink, or only the one on `only` (the selection) when it is not -1
  void drawNavLinks(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, Entity only);
  bool renderNavLinkSection(Engine &engine, ComponentManager &componentManager); // true when it removed the component
  // The scatter brush (see scatter())
  Scatter m_scatter;
  bool m_bakeCubemapsNext = false;  // Bake All: once the lighting is done
  bool m_scatterStroke = false;     // a stroke (the left button held after a press in the view) is going on
  glm::vec3 m_scatterLastDab{0.0f}; // where the stroke last added or removed
  std::mt19937 m_scatterRng{20261207u};
  bool m_scatterActive = false; // the view's clicks paint this frame (Paint on, editing, the editor has the view)
  void renderScatterTab(Engine &engine);
  void updateScatterBrush(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);

  // The Terrain window, and its brush that sculpts and paints the ground (terrainTool.cpp)
  bool m_showTerrain = false;
  bool m_terrainVisible = false; // not behind another tab: no brush is out while it is
  bool m_terrainFocus = false;   // to the front, the next time it is drawn
  TerrainTab m_terrainTab = TerrainTab::Sculpt;
  std::optional<TerrainTab> m_terrainTabWanted; // to switch to, until it is the one drawn
  Entity terrainTarget(ComponentManager &componentManager) const;
  void renderTerrainWindow(Engine &engine, ComponentManager &componentManager);
  void renderTerrainTab(Engine &engine, struct Terrain &terrain, TerrainTab tab);
  TerrainTool m_terrainTool;
  bool m_terrainActive = false;             // it has the view's clicks this frame
  bool m_terrainStroke = false;             // its button is held
  Entity m_terrainStrokeOn = -1;            // the ground of the stroke
  std::weak_ptr<TerrainData> m_terrainData; // what the stroke is changing
  float m_terrainTarget = 0.0f;             // Flatten: the height where the stroke began
  void drawTerrain(Engine &engine, Entity entity, struct Terrain &terrain, SDL_Window *window);
  void endTerrainStroke();
  void updateTerrainBrush(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void drawBrushCircle(SystemManager &systemManager, ComponentManager &componentManager,
                       const std::function<glm::vec3(float)> &at, unsigned color) const;
  Entity scatterGroup(Engine &engine, ComponentManager &componentManager); // the active scene's, made when missing
  void scatterDab(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                  const glm::vec3 &center, bool erase);
  std::unordered_set<std::string> m_autoBoundsDirty; // area scenes dirty last frame (see updateAutoBounds)
  int m_selectedSceneArea = -1;                      // the area selected in the active scene's Explorer (-1: none)
  bool m_environmentSelected = false;                // the Environment row selected in the Explorer
  int m_selectedSceneId = -1;                        // the scene selected in the Scene Explorer (-1: none)
  bool m_openSceneRequest = false;                   // Ctrl+O / Open Scene... modal
  std::string m_openAreaPromptPath;                  // area file opened directly: asks whether to open its parent scene
  std::string m_openAreaPromptParent;                // the parent scene that lists m_openAreaPromptPath
  std::string m_editingAreaParent;    // cached parent scene stem when editing an area alone (for title bar)
  std::string m_cachedAreaParentKey;  // active scene key for which m_cachedAreaParentStem was computed
  std::string m_cachedAreaParentStem; // cached parent stem from findParentSceneOfArea (cleared on save/open)
  std::string m_statusMessage;        // transient status / error message shown in the main menu bar
  bool m_statusError = false;
  float m_statusTimer = 0.0f;
  glm::mat4 m_sceneGizmo{1.0f};       // the scene gizmo's matrix during a drag (ImGuizmo edits it in place)
  bool sceneSelected(Engine &engine); // the selected scene is still open (else the selection is dropped)
  void selectEnvironment();
  void selectSceneArea(int index);
  bool addSceneArea(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                    const std::string &scenePath);
  std::string findParentSceneOfArea(const std::string &areaPath) const;
  void renderSceneGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderSceneSection(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderEnvironmentSection(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderSceneAreaSection(Engine &engine);
  void renderOpenSceneDialog(Engine &engine);
  void renderOpenAreaPrompt(Engine &engine);
  bool m_showStreaming = false;
  bool m_showAgents = false;
  bool m_showHitboxes = false;
  bool m_deleteRequested = false;   // from a context menu: done at the next frame, not while the lists are drawn
  bool m_scrollToSelection = false; // the scene explorer brings the entity a click selected into view
  char m_sceneFilter[128] = "";     // the scene list's search box
  void renderGizmoControls();

  // Performance overlay, averaged over kStatsWindow seconds so the numbers stay readable
  static constexpr float kStatsWindow = 0.5f;
  float m_statsElapsed = 0.0f;
  float m_statsWork = 0.0f;
  float m_statsMaxFrame = 0.0f;
  int m_statsFrames = 0;
  float m_shownFps = 0.0f;
  float m_shownFrameMs = 0.0f;
  float m_shownWorkMs = 0.0f;
  float m_shownMaxMs = 0.0f;

  void renderStatsOverlay(Engine &engine, SystemManager &systemManager);
  // The Profiler panel (editor/editorProfiler.cpp): the frame-time graph and the table of stages, frozen on request
  void renderProfilerPanel(Engine &engine);
  bool m_showProfiler = false;
  bool m_profilerFrozen = false;
  int m_profilerFocusFrames = 0;
  bool m_profilerWasOpen = false;           // last frame, to bring the panel forward when it opens
  std::vector<ProfileEntry> m_profilerRows; // what the panel shows: the live profile, or the frozen copy
  std::vector<ProfileFrame> m_profilerFrames;
  void renderSettingsPanel(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
                           ComponentManager &componentManager);
  void renderSceneExplorer(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // Undo, Redo, Edit (freeze), Play and Stop, at the top of the screen
  void renderPlayToolbar(Engine &engine, SystemManager &systemManager);
  // Ctrl+Z undoes, Ctrl+Shift+Z and Ctrl+Y redo (Cmd on macOS, as for ImGui's Ctrl)
  void handleHistoryShortcuts(Engine &engine, SystemManager &systemManager);
  // Ctrl+D duplicates the selected entity and its children, Ctrl+C / Ctrl+V copy and paste them through the system
  // clipboard, Delete (Backspace too) deletes them; each is one undo step
  void handleEditShortcuts(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void copySelected(SystemManager &systemManager, ComponentManager &componentManager);
  void pasteClipboard(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void deleteSelected(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // The right-click menu of the entity just drawn (hierarchy and section lists)
  void entityContextMenu(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                         Entity entity);
  // Opens an undo step when a click lands on the editor and closes it when the edit is over (Engine::beginCheckpoint)
  void beginEditTracking(Engine &engine);
  void endEditTracking(Engine &engine);
  // Hierarchy: the families (entities with a parent or children) as trees; drag an entity onto another to attach it,
  // onto the empty space below to detach it
  struct ExplorerList; // explorerList.cpp
  void renderHierarchy(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  std::vector<Entity> pasteIntoScene(Engine &engine, SceneSerializer &serializer, const std::string &text);
  void dragToParent(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, Entity entity,
                    const std::string &label);
  // In the Properties panel: the entity's parent, and saving it with its children as a prefab
  void renderParentAndPrefab(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderPropertiesPanel(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderEntityHeader(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // The selected entity's components; true when one was removed, and the rest left for the next frame
  bool renderComponentSections(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                               SDL_Window *window);
  void renderAddComponentMenu(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                              SDL_Window *window);
  void drawTransform(ComponentManager &componentManager);
  void drawLight(Engine &engine, Entity entity, Light &light);
  void drawAnimator(Engine &engine, Entity entity, struct Animator &animator);

  // --- Assets and linked prefabs (editor/editorAssets.cpp)
  AssetBrowser m_assets;
  bool m_assetsOpenRequest = false; // bring the Assets panel to the front at the next frame (Select prefab file)
  Entity m_overrideRoot = -1;       // the instance whose overrides are listed in Properties
  double m_overrideTime = -1000.0;
  std::vector<std::string> m_overrideList;
  void renderAssetPanel(Engine &engine, SystemManager &systemManager);
  void handleAssetEvent(Engine &engine, SystemManager &systemManager, const AssetBrowser::Event &event);
  // An asset being dragged over the view: shows where it would go, and on release places it or hands it to the
  // entity under the cursor
  void handleAssetDrop(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  // Files and folders dropped on the window from the system's file manager: brought into the folder the Assets panel
  // shows (editor/assetImport.h), shown there; a model or prefab dropped over the Game view is also placed
  // where it landed, as one dragged from the Assets panel is
  void handleDroppedFiles(Engine &engine, SystemManager &systemManager);
  // A script or a sound dropped on an entity gives it (or replaces) its Script or AudioSource; false if the asset is
  // not one of those
  bool assignAssetToEntity(Engine &engine, ComponentManager &componentManager, Entity entity, const std::string &asset);
  // A model or a prefab placed at `point`, selected. On a surface (its normal given) it rests there (restOnSurface).
  Entity placeAsset(Engine &engine, SystemManager &systemManager, const std::string &asset, const glm::vec3 &point,
                    const std::optional<glm::vec3> &surfaceNormal);
  void requestSceneLoad(Engine &engine, const std::string &asset);
  // --- The File menu and its dialogs (editor/editorScenes.cpp)
  SceneAction m_pendingScene; // asked for while the scene has unsaved changes: the dialog decides
  SceneAction m_afterSaveAs;  // what to do once Save As has written the file (it was "Save and ...")
  std::vector<std::string> m_recentScenes;
  struct NameDialog {
    std::string path; // "" while it is closed
    bool duplicate = false;
    bool request = false;             // to be opened
    std::vector<std::string> scripts; // after a rename: those with the old name, shown until OK
  };
  NameDialog m_nameDialog;
  char m_sceneName[128] = "";
  std::string m_sceneNameError;
  void renderNameDialog(Engine &engine);
  struct SaveMaterialDialog {
    bool request = false;
    Entity entity = -1;
    int part = -1;
    bool hasEmbeddedTextures = false;
    char name[128] = "";
    std::string error;
  } m_saveMaterialDialog;
  void renderSaveMaterialDialog(Engine &engine);
  // Save as Prefab (the inspector's button and the Explorer's menu): the entity and its children into
  // assets/prefabs/<name>.json, under a name asked for, with a question before an existing file is replaced
  struct SavePrefabDialog {
    bool request = false;
    Entity entity = -1;
    char name[128] = "";
    std::string overwrite; // the file asked about, "" while not asking
    std::string error;
    bool testing = false; // engine.isTesting() when opened: Play or Stop meanwhile closes it
  } m_savePrefabDialog;
  void renderSavePrefabDialog(Engine &engine);
  struct TextureSetPicker {
    bool request = false;
    Entity entity = -1;
    int part = -1;
    std::vector<TextureSet> sets;
  } m_textureSetPicker;
  AssetHistory::Step materialStep(ResourceSystem &resourceSystem, const std::string &file) const;
  void applyTextureSetToPart(Engine &engine, Entity entity, int part, const TextureSet &set);
  void renderTextureSetPicker(Engine &engine);
  std::string m_deletingArea; // deleteArea: goes from the scene's list once its unload goes ahead
  std::string m_areaToDelete; // asked for while the list of areas is being drawn
  void removeArea(Engine &engine, const std::string &scene);
  bool m_saveAsRequest = false;              // open the Save As dialog at the next frame
  std::vector<std::string> m_openSceneFiles; // the Open Scene dialog's list, read as it opens
  char m_saveAsName[128] = "";
  std::string m_saveAsOverwrite; // the name waiting for the overwrite confirmation
  std::string m_saveAsError;
  void renderMainMenuBar(Engine &engine);
  void handleSceneShortcuts(Engine &engine, SystemManager &systemManager);
  void performScene(Engine &engine, const SceneAction &action);
  // Saves every open scene with unsaved changes that has a file; false if one has no file yet, or a write failed
  bool saveDirtyScenes(Engine &engine);
  void renderSceneLoadDialog(Engine &engine);
  // A scene dragged from the Assets panel onto the Scene Explorer is added to the open ones
  void acceptSceneDrop(Engine &engine, ImVec2 min, ImVec2 max);
  void renderSaveAsDialog(Engine &engine);
  // In Properties: the prefab an entity is an instance of, its overrides, Apply / Revert / Unpack
  void renderPrefabLink(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);

  static void fileDialogCallback(void *userdata, const char *const *filelist, int filter);

  bool renderCameraInspector(Entity entity, SystemManager &systemManager, ComponentManager &componentManager,
                             ResourceSystem &resourceSystem, SDL_Window *window);
  bool renderParticleInspector(Entity entity, ComponentManager &componentManager);
  struct ModelInspector; // modelInspector.cpp
  bool renderModelInspector(Engine &engine, Entity entity, ComponentManager &componentManager,
                            ResourceSystem &resourceSystem, RenderSystem &renderSystem, SDL_Window *window);
  // Inline rename in Scene Explorer (Enter or right-click > Rename)
  Entity m_renamingEntity = -1;
  bool m_renameFocus = false;
  bool m_explorerFocused = false; // last frame: Enter renames only there
  char m_renameBuf[128] = "";
  void beginRename(ComponentManager &componentManager, Entity entity);
  // Frame the active camera on the selected entity (F or double-click in Explorer)
  void focusEntity(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, Entity entity);

  struct PendingFileCreate {
    enum class Kind { None, Model, Prefab, AttachModel } kind = Kind::None;
    Entity parent = -1;
    std::string scenePath;
  } m_pendingFileCreate;
  void pollPendingFileCreate(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void renderCreateEntityMenuItems(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                   Entity parent = -1, const std::string &scenePath = {});
  void renderAddEntityPopup(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
};
