#pragma once
// Skeletal animation: poses the skeleton of every animated model with an Animator from its clip (crossfading between
// two while switching) and keeps the joint matrices the renderer skins with.

#include "components/springBones.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "foundation/workerPool.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/animation/animationEvent.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/inverseKinematics.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ResourceSystem;
struct MeshAnimation;
struct AnimationClip;
struct NodePose;
struct SkeletonNode;
struct Animator;
struct Model;
struct Transform;
struct AnimationStateMachine;

class AnimationSystem : public BaseSystem {
public:
  AnimationSystem(ComponentManager &componentManager, ResourceSystem &resourceSystem)
      : m_componentManager(componentManager), m_resourceSystem(resourceSystem) {}

  // Runs every AnimationStateMachine (parameters read, transitions fired), then advances every Animator by deltaTime
  // (0 while paused: it holds its pose, and the machines wait)
  void update(float deltaTime);

  // Whether many characters are posed by several threads (the default) or by the calling one alone. The poses are the
  // same; off only to compare.
  void setParallel(bool enabled) { m_parallel = enabled; }

  // Detail by size: a character small on the screen is posed 30, 20 or 15 times a second instead of every frame (its
  // clocks, events and root motion go on as ever), and far enough its feet are not planted on the ground either. `view`
  // is where the camera is and how it magnifies (a projection matrix's [1][1]); `bias` is the player's (above 1 keeps
  // the detail farther away, 0 all of it), as for the models' levels of detail. A model with `lod` off, or held by a
  // ragdoll, is posed every frame. Without a view, all are.
  struct View {
    glm::vec3 position{0.0f};
    float magnification = 0.0f;
    float bias = 1.0f;
  };
  void setView(const View &view) { m_view = view; }
  // Off in deterministic runs
  void setDetailBySize(bool enabled) { m_detailBySize = enabled; }
  // How many characters the last update posed
  size_t posedCount() const { return m_posedCount; }

  // A state machine's definition, read from the file once and again after it changes on disk; null for a file that is
  // missing or invalid (logged once, with the reason). The pointer stays good while the caller holds it.
  std::shared_ptr<const AnimationGraph> graph(const std::string &path);
  // The Animator window's live reload: the definition of `path` becomes `data` at once (running machines take it on
  // their next frame), until the file changes on disk. False, with the machine unchanged, when `data` does not parse.
  bool replaceGraph(const std::string &path, const nlohmann::json &data);
  // Forgets a definition so the next graph() reads the file again (the Animator window's Discard and Revert)
  void forgetGraph(const std::string &path) { m_graphs.erase(path); }
  // Gives the running machines of this file the value of a parameter the window renamed in it, so it survives the
  // rename
  void renameParameter(const std::string &path, const std::string &from, const std::string &to);
  // A model got more clips (GameEntity::addClips): what was worked out from its clips, and where they are, is
  // forgotten
  void clipsChanged() {
    m_rootChannels.clear();
    m_rootNodes.clear();
  }
  // The length in seconds of a clip of the entity's model (0 when it has none): the Animator window's progress bar
  float clipDuration(Entity entity, const std::string &clip) const;
  // Whether the entity's state machine has a state of that name (a top-level one)
  bool hasState(Entity entity, const std::string &state);
  // Puts the machine in that state, from its start, whatever its transitions say; they go on from there. False when it
  // has no such state.
  bool playState(Entity entity, const std::string &state, float fadeSeconds);
  // Puts the entity's state machine in its default state if it has not started (the Animator is added if needed)
  void startMachine(Entity entity);
  // Makes the machine start over from the default state with every parameter at the file's initial value
  void restartMachine(Entity entity);

  // The state changes since the last call, oldest first: the entity, the layer ("base" for the top-level states), the
  // state it left and the one it entered
  struct StateChange {
    Entity entity;
    std::string layer, from, to;
  };
  std::vector<StateChange> takeStateChanges();

  // The animation events since the last call, oldest first, for the entity that has them. They are collected while the
  // machines run and delivered afterwards, so a listener may change anything.
  struct PendingEvent {
    Entity entity;
    AnimationEvent event;
  };
  std::vector<PendingEvent> takeEvents();
  // Notes that an event is being delivered, before anyone is told: between a window's Begin and its End,
  // inWindow is true. The Engine calls it for every event it takes, also those of entities that are gone by then.
  void announce(const PendingEvent &pending);
  // Whether a window of that name is open on the entity, in any layer, as far as the events delivered tell
  bool inWindow(Entity entity, std::string_view name) const;
  // The names of the windows open in one of the entity's layers ("base" for the top-level states), for the editor
  std::vector<std::string> openWindows(Entity entity, const std::string &layer) const;
  // Closes the windows open in a layer (an End each), or in all of them
  void closeWindows(Entity entity, std::string_view layer);
  void closeAllWindows(Entity entity);

  // Switches the entity's animator to `clip`, fading from what it plays over `fadeSeconds` (none when 0); the time
  // starts over. What it fades out is what is on screen: a blend is faded out whole, the clip keeps its own speed and
  // loop, and switching again in the middle of a fade fades out the pose the fade had reached, so nothing jumps.
  // `animation` is the model's, for names and lengths (may be null). `layer` is 0 for the Animator's own playback, a
  // state machine layer's number plus one for the playback of that layer.
  // `rootMotion` is what the new clip does with its root bone's movement (layers never have any).
  void crossfade(Entity entity, Animator &animator, const MeshAnimation *animation, const std::string &clip,
                 float fadeSeconds, bool loop, int layer = 0, const RootMotion &rootMotion = RootMotion());

  // Root motion (docs/animation.md, "Root motion"). The base layer's clips whose state asks for it (or a manual play)
  // take the root bone's horizontal movement out of the pose; update works out how far that moved the model this frame,
  // and this hands it to the character (the CharacterController up the parents from the machine's entity, else the
  // entity itself) in the physics step that follows: as `move`, so collisions, slopes and steps still count. Call it
  // after whatever else sets `move` (scripts, agents) and right before PhysicsSystem::update; while root motion is
  // active it owns the horizontal movement, and what others set is overwritten. Does nothing for deltaTime <= 0.
  void applyRootMotion(float deltaTime);
  // Whether root motion moves the entity: it is the one animated, or the one it moves (the character)
  bool rootMotionActive(Entity entity) const;
  // What root motion moved the entity by in the last step, in world space (zero when it is not active)
  glm::vec3 rootMotionDelta(Entity entity) const;

  // Foot IK (docs/characters.md, "Foot IK"): a graph with "footIK" plants the feet of its character on the ground
  // below. The ground comes from `probe`, which the Engine points at the physics world: `count` (at most kGroundRays)
  // rays from `origins` straight down for `distance`, not hitting `ignore` (the character itself), each with the point
  // and the surface normal it hit. It is called from several threads at once.
  struct GroundHit {
    bool found = false;
    glm::vec3 point{0.0f}, normal{0.0f, 1.0f, 0.0f};
  };
  static constexpr size_t kGroundRays = 3; // under the character and under each foot
  using GroundProbe =
      std::function<void(const glm::vec3 *origins, size_t count, float distance, Entity ignore, GroundHit *hits)>;
  void setGroundProbe(GroundProbe probe) { m_groundProbe = std::move(probe); }
  // What foot IK did to an entity's pose in the last update: how much it applies (0 to 1: faded out in the air and in
  // states that turn it off) and how far the pelvis was lowered (world units, 0 or less)
  struct FootIKInfo {
    float weight = 0.0f;
    float pelvisOffset = 0.0f;
  };
  FootIKInfo footIKInfo(Entity entity) const;

  // Look-at (docs/characters.md, "Look-at"): the bones of the entity's skeleton turn toward a world point, or toward an
  // entity (its position, followed), after the animation. Smoothed in and out; `clearLookAt` lets it go. `entity` is
  // the animated model. A skeleton with none of the bones asked for ignores it.
  void lookAtPoint(Entity entity, const glm::vec3 &point, const LookAtOptions &options);
  void lookAtEntity(Entity entity, Entity target, const LookAtOptions &options);
  void clearLookAt(Entity entity);
  // Whether it is turning toward something (not while easing out after clearLookAt)
  bool isLookingAt(Entity entity) const;

  // Spring bones (docs/characters.md, "Spring bones"): snaps every chain of the entity back to the animated pose on the
  // next update (no velocity, no swing), e.g. after moving a character by hand.
  void resetSpringBones(Entity entity);

  // World-space bone segments and colliders of the entity's spring bones, for Debug views > Show spring bones
  struct SpringDebugSegment {
    glm::vec3 head{0.0f}, tail{0.0f};
  };
  struct SpringDebugCollider {
    glm::vec3 a{0.0f}, b{0.0f};
    float radius = 0.0f;
  };
  void springBoneDebug(Entity entity, std::vector<SpringDebugSegment> &segments,
                       std::vector<SpringDebugCollider> &colliders) const;

  // A pose from outside (the ragdoll): the model-space transform of each node flagged in `active`, taken in place of
  // the animation's by `weight` (1: all of it, 0 or less: none), in nodes' skeleton order and not scaled. Kept until
  // cleared, so give it again every frame the nodes move.
  void setPoseOverride(Entity entity, const std::vector<glm::mat4> &globals, const std::vector<uint8_t> &active,
                       float weight);
  void clearPoseOverride(Entity entity);
  // The editor's preview (the Animator window's timeline scrubbed while the game is frozen): in the next update the
  // entity shows `clip` at `time` seconds instead of what its Animator and machine say, with no layers, IK or events.
  // For that one update only (the window asks again each frame it wants it), and nothing of it is saved: the component
  // is not touched.
  void setPreviewPose(Entity entity, const std::string &clip, float time);
  // Where each node of the entity's skeleton is in the model's space now (pose or rest pose); null without a skinned
  // model
  const std::vector<glm::mat4> *getNodeGlobals(Entity entity) const;
  bool currentGlobals(Entity entity, std::vector<glm::mat4> &globals) const;

  // The joint matrices to skin the entity's model with this frame: its Animator's pose, or the model's rest pose
  // when it has none; null for a static model
  const std::vector<glm::mat4> *getJointMatrices(Entity entity) const;

private:
  ComponentManager &m_componentManager;
  ResourceSystem &m_resourceSystem;
  struct CachedGraph {
    std::shared_ptr<const AnimationGraph> graph; // null when the file was not usable
    std::filesystem::file_time_type modified;
    bool exists = false;
  };
  std::unordered_map<std::string, CachedGraph> m_graphs;
  int m_graphCheck = 0; // frames since the definition files were last looked at
  std::vector<StateChange> m_changes;

  // Animation events. A window that is open is a record here, not in the component, so that one whose machine was
  // removed (or whose entity was destroyed) is still known and gets its End. It stays until that End is delivered.
  struct OpenWindow {
    std::string layer, state, name;
    int index = 0;          // of the event in the state's list
    bool announced = false; // its Begin was delivered
    bool closing = false;   // its End is queued
  };
  // What advance needs to tell where a playback's clock crossed events: the state it plays, in which layer, whether
  // the state's clock has moved before, and whether nothing is to be heard (a layer that shows nothing, a manual play)
  struct EventSource {
    const AnimationGraph::State *state = nullptr;
    const std::string *layer = nullptr;
    bool *clockMoved = nullptr;
    bool muted = false;
  };
  std::unordered_map<Entity, std::vector<OpenWindow>> m_windows;
  std::vector<PendingEvent> m_events;

  void queueEvent(Entity entity, const std::string &name, AnimationEvent::Phase phase, const std::string &layer,
                  const std::string &state);
  OpenWindow *openWindow(Entity entity, const std::string &layer, int index);
  void moveEvents(Entity entity, const EventSource &source, bool loop, float before, float after, float travel);
  void validateWindows(Entity entity, const AnimationStateMachine &machine, const AnimationGraph &graph);

  const MeshAnimation *animationOf(Entity entity) const;
  void enterState(Entity entity, AnimationStateMachine &machine, const AnimationGraph &graph, int state,
                  float fadeSeconds);
  void enterLayerState(Entity entity, AnimationStateMachine &machine, const AnimationGraph &graph, int layerIndex,
                       int state, float fadeSeconds);
  // For a state with a `timeParam`: sets the playback's speed so that this frame takes its clock to where the parameter
  // says (round a loop by the shorter way), so events, root motion and a fade see an ordinary move. With a `deltaTime`
  // of 0 it is put there.
  static void driveClock(Animator &playback, const AnimationGraph::State &state, const AnimationStateMachine &machine,
                         const AnimationGraph &graph, const MeshAnimation *animation, float deltaTime);
  // Runs the machine; returns the index of the base state it is in afterwards (-1 when its file did not load), and
  // gives the definition it ran with to `held`
  int runMachine(Entity entity, AnimationStateMachine &machine, float deltaTime,
                 std::shared_ptr<const AnimationGraph> *held = nullptr);
  // What update found out about each machine this frame, by entity, so the posing need not look it up again
  struct Running {
    Entity entity;
    std::shared_ptr<const AnimationGraph> graph;
    int state;
  };
  std::vector<Running> m_running; // scratch, ascending by entity
  void reloadChangedGraphs();

  // What advance of the base layer gathers for root motion in a frame: the node, and the weighted horizontal movement
  // of the model (scale applied; yaw in radians) with the share of the pose that has root motion
  struct RootExtract {
    int node = -1;
    glm::vec3 delta{0.0f};
    float yaw = 0.0f;
    float weight = 0.0f;
    glm::mat3 toModel{1.0f}; // from the root node's local space into the model's
  };

  // Posing is in two steps. The first goes over the characters one by one, on the main thread: clocks, events, root
  // motion, and everything shared between characters (the caches, the maps), leaving a PoseJob for each. The second
  // works out the poses from those, by several threads at once: it only reads what is shared, and writes to what is
  // the character's own.

  // The clips a playback plays now, in the model: one by its own clock, in seconds, or those of a blend, by the phase
  // of their cycle
  struct ClipMix {
    static constexpr int kMost = 8; // more than a place in a blend has around it: the rest would hardly show
    struct Part {
      const AnimationClip *clip = nullptr;
      float share = 0.0f;
      float speed = 1.0f;
    };
    std::array<Part, kMost> parts;
    int count = 0;
    bool phase = false;

    const Part *begin() const { return parts.data(); }
    const Part *end() const { return parts.data() + count; }
    // Seconds one cycle takes: a blend goes at the pace of the mix of its clips' lengths
    float length() const;
    // How far the clock moves in a frame, and where it is in the cycle, 0 to 1
    float travel(float deltaTime, float speed) const;
    float cycle(float time) const;
    static ClipMix of(const MeshAnimation &animation, const std::string &clip, const std::vector<ClipShare> &blend);
  };
  struct RootSample {
    glm::vec3 position{0.0f};
    float yaw = 0.0f; // radians
  };
  // Holds the root where its clip starts, for a playback with root motion
  struct RootPin {
    int node = -1; // none
    RootSample start;
    bool rotation = false;
  };
  // What a playback shows in a frame: a clip, or several mixed, over what it fades out of by `mix` (1: all of it):
  // another playback, or a pose kept when a fade was interrupted
  struct PlaybackPose {
    ClipMix clips;
    float time = 0.0f;
    RootPin pin;
    float mix = 1.0f;
    ClipMix from; // none: it fades out of no playback
    float fromTime = 0.0f;
    RootPin fromPin;
    const std::vector<NodePose> *frozen = nullptr;
    std::vector<NodePose> *keep = nullptr; // where the pose shown is kept, while a fade may be interrupted
  };
  // Advances one playback (the Animator's, or a layer's) by deltaTime, and tells what it shows in `shown` (not when
  // `wanted` is false: only the clocks move). False when its clip is not in the model.
  // `events`, when given, is where the clock's move is looked at for animation events.
  bool advance(Entity entity, int slot, Animator &playback, const MeshAnimation &animation, float deltaTime,
               bool wanted, PlaybackPose &shown, const EventSource *events = nullptr, RootExtract *root = nullptr);
  void advanceLayers(Entity entity, AnimationStateMachine &machine, const std::shared_ptr<const AnimationGraph> &graph,
                     uint32_t meshHandle, const MeshAnimation &animation, float deltaTime);

  struct Mask;
  struct LayerPose {
    PlaybackPose playback;
    float weight = 0.0f;
    const Mask *mask = nullptr;
    bool additive = false; // measured from the first frames of these clips, mixed by their shares
    ClipMix reference;
    std::array<const std::vector<NodePose> *, ClipMix::kMost> referencePoses{};
  };
  struct FootRig;
  struct FootState;
  struct LookAtState;
  struct PoseOverride;
  struct SpringState;
  struct PoseJob {
    Entity entity = -1;
    const MeshAnimation *animation = nullptr;
    bool posed = false; // false: the base plays nothing, and the rest pose is what the others go over
    PlaybackPose base;
    size_t firstLayer = 0, layerCount = 0; // in m_layerPoses
    const FootRig *footRig = nullptr;      // null: no foot IK
    FootState *foot = nullptr;
    bool footAllowed = false;
    float footMaxStep = 0.0f;
    LookAtState *look = nullptr;
    const PoseOverride *external = nullptr;
    SpringState *springs = nullptr;
    float springWeight = 0.0f;
    glm::mat4 world{1.0f};
    float deltaTime = 0.0f;                                       // since it was last posed
    std::vector<glm::mat4> *globals = nullptr, *joints = nullptr; // where the result goes
  };
  // What one thread poses with
  struct alignas(64) PoseScratch {
    struct WorldCollider {
      glm::vec3 a{0.0f}, b{0.0f};
      float radius = 0.0f;
    };
    std::vector<NodePose> pose, blend, fade, layer;
    std::vector<glm::mat4> globals, animated;
    std::vector<WorldCollider> springColliders;
  };
  std::vector<PoseJob> m_poseJobs;     // this frame's
  std::vector<LayerPose> m_layerPoses; // the jobs' layers
  std::vector<PoseScratch> m_poseScratch;
  std::unique_ptr<WorkerPool> m_workers; // made when there are first enough characters to share out
  bool m_parallel = true;
  void runPoseJobs();
  void pose(const PoseJob &job, PoseScratch &scratch) const;

  View m_view;
  bool m_detailBySize = true;
  size_t m_posedCount = 0;
  uint64_t m_updates = 0;
  // An animated character's pose in between the frames it is posed in
  struct Posed {
    const MeshAnimation *animation = nullptr; // what its joints are of
    float waited = 0.0f;                      // seconds since it was posed
    float due = 0.0f;                         // and until it is again
    uint64_t update = 0;                      // the last one it was in
  };
  std::unordered_map<Entity, Posed> m_posed;
  // How long a character may keep a pose, in seconds (0: posed every frame)
  float poseInterval(const Model &model, const Transform *transform) const;
  // The pose of a playback's clips, mixed
  static void samplePose(const MeshAnimation &animation, const ClipMix &clips, float time, const uint8_t *active,
                         std::vector<NodePose> &pose, std::vector<NodePose> &scratch);
  static void posePlayback(const MeshAnimation &animation, const PlaybackPose &shown, const uint8_t *active,
                           std::vector<NodePose> &pose, PoseScratch &scratch);
  static void poseLayer(const MeshAnimation &animation, const LayerPose &layer, std::vector<NodePose> &pose,
                        PoseScratch &scratch);

  // A layer's mask for a model, worked out once per graph and model: the weight of each node of the skeleton, and a
  // flag per node that says whether it has any, so that the others are not posed
  struct Mask {
    std::vector<float> weights;
    std::vector<uint8_t> active;
  };
  // Null for a layer that has no mask (every node at 1)
  const Mask *maskOf(const std::shared_ptr<const AnimationGraph> &graph, size_t layer, uint32_t meshHandle,
                     const MeshAnimation &animation);
  // The pose of the clip at time 0 (kept in the model), what an additive clip is measured from
  static const std::vector<NodePose> &firstFrame(const MeshAnimation &animation, const AnimationClip &clip);

  // The poses a playback keeps while it fades: the last one it showed (what an interrupting fade starts from) and the
  // frozen one it fades out when interrupted. Only while a fade runs; gone with the entity, like the joints.
  struct Snapshot {
    std::vector<NodePose> last, frozen;
    bool seen = false;
  };
  std::unordered_map<uint64_t, Snapshot> m_snapshots;
  static uint64_t snapshotKey(Entity entity, int slot) { return (static_cast<uint64_t>(entity) << 16) | slot; }

  struct MaskKey {
    const AnimationGraph *graph;
    size_t layer;
    uint32_t mesh;
    bool operator<(const MaskKey &o) const { return std::tie(graph, layer, mesh) < std::tie(o.graph, o.layer, o.mesh); }
  };
  // Holding the graph keeps its address from being reused by another one while an entry points at it
  struct CachedMask {
    std::shared_ptr<const AnimationGraph> graph;
    Mask mask;
  };
  std::map<MaskKey, CachedMask> m_masks;

  // Root motion: what update left for applyRootMotion, by the entity animated
  struct RootMotionRecord {
    Entity target = -1;       // what it moves
    glm::vec3 pending{0.0f};  // world space, horizontal, for the next applyRootMotion
    float pendingTime = 0.0f; // the seconds of the frame that made it
    float pendingYaw = 0.0f;  // degrees about the vertical axis
    float weight = 0.0f;      // how much of the pose is root-motion clips, as of the last update: > 0 is active
    glm::vec3 applied{0.0f};  // what the last applyRootMotion gave
    glm::vec3 given{0.0f};    // the `move` it set, to tell whether anyone changed it since
    bool owns = false;        // it has set the target's `move` and not given it back
    bool touched = false;     // scratch of update
  };
  std::unordered_map<Entity, RootMotionRecord> m_rootMotion;
  // The node of a model whose movement is root motion, by model and the graph's choice (the name or ""), found once;
  // with what carries its rest-pose parents' transform into the model's space
  struct RootNode {
    int node = -1;
    glm::mat3 toModel{1.0f};
    // The chosen node's name and the skeleton's size when cached: a skeleton at a reused address will not match them
    std::string nodeName;
    size_t nodeCount = 0;
  };
  std::map<std::pair<const MeshAnimation *, std::string>, RootNode> m_rootNodes;
  // The channels of a clip that move a node (translation, rotation: the index in the clip's channels, or -1)
  std::map<std::tuple<const AnimationClip *, int>, std::pair<int, int>> m_rootChannels;
  void handOverRootMotion(Entity entity, const RootExtract &extract, float deltaTime);
  const RootNode &rootNodeOf(const MeshAnimation &animation, const std::string &name, uint32_t meshHandle);
  RootSample rootSample(const MeshAnimation &animation, const AnimationClip &clip, int node, float time);
  // How far the root node moved (position, yaw) while the clock of a clip went from `from` to `to`: laps of a loop, a
  // clip that stops at its ends and a clock going backward counted
  RootSample rootMove(const MeshAnimation &animation, const AnimationClip &clip, int node, float from, float to,
                      bool loop);
  // The same for the clips of a playback, mixed (for a blend, `from` and `to` are phases)
  RootSample rootMoveOf(const MeshAnimation &animation, const ClipMix &clips, int node, float from, float to,
                        bool loop);
  RootPin pinOf(const MeshAnimation &animation, const ClipMix &clips, const RootMotion &motion, int node);

  // ---- Inverse kinematics (animationSystemIK.cpp) ----
  struct FootRig {
    struct Leg {
      int hip = -1, knee = -1, foot = -1;
    };
    std::vector<Leg> legs;
    int pelvis = -1;
    float ankle = 0.0f; // the foot joint's height above the model's origin at rest, in model units
    bool valid = false;
  };
  struct CachedFootRig {
    std::shared_ptr<const AnimationGraph> graph;
    FootRig rig;
  };
  std::map<std::pair<const AnimationGraph *, const MeshAnimation *>, CachedFootRig> m_footRigs;
  const FootRig &footRigOf(const std::shared_ptr<const AnimationGraph> &graph, const MeshAnimation &animation);
  struct FootState {
    float weight = 0.0f;
    float pelvis = 0.0f;
    float offset[2] = {0.0f, 0.0f}; // smoothed ground height under each foot relative to under the character
    glm::vec3 normal[2] = {glm::vec3(0, 1, 0), glm::vec3(0, 1, 0)};
    bool seen = false;
  };
  std::unordered_map<Entity, FootState> m_footStates;
  GroundProbe m_groundProbe;
  void applyFootIK(const PoseJob &job, std::vector<NodePose> &pose, PoseScratch &scratch) const;

  struct LookAtState {
    LookAtOptions options;
    bool targeted = false;
    Entity targetEntity = -1;
    glm::vec3 point{0.0f};
    glm::quat applied{1.0f, 0.0f, 0.0f, 0.0f}; // the smoothed turn of the whole chain, in model space
    std::vector<int> chain;                    // nodes, root first
    const MeshAnimation *chainFor = nullptr;
    glm::vec3 tipForward{0.0f, 0.0f, 1.0f}; // the last node's facing in its own space
  };
  std::unordered_map<Entity, LookAtState> m_lookAts;
  // Finds the bones that turn, when that is not known yet
  static void prepareLookAt(LookAtState &state, const MeshAnimation &animation);
  void applyLookAt(Entity entity, LookAtState &state, const MeshAnimation &animation, float deltaTime,
                   std::vector<NodePose> &pose, PoseScratch &scratch) const;

  struct PoseOverride {
    std::vector<glm::mat4> globals;
    std::vector<uint8_t> active;
    float weight = 1.0f;
  };
  std::unordered_map<Entity, PoseOverride> m_overrides;
  static void applyPoseOverride(const PoseOverride &external, const MeshAnimation &animation,
                                std::vector<NodePose> &pose, PoseScratch &scratch);

  // ---- Spring bones (animationSystemSprings.cpp) ----
  struct SpringState {
    struct Node {
      int node = -1;
      int child = -1; // first child node in the skeleton, or -1 for a leaf
      glm::vec3 current{0.0f};
      glm::vec3 previous{0.0f};
      glm::quat simulatedRotation{1.0f, 0.0f, 0.0f, 0.0f};
    };
    struct Chain {
      size_t sourceIndex = 0;
      int root = -1;
      float stiffness = 1.0f;
      float drag = 0.4f;
      glm::vec3 gravity{0.0f, -1.0f, 0.0f};
      float radius = 0.02f;
      bool rootSimulated = false; // the root swings with another chain (an outer one, simulated before this one)
      std::vector<Node> nodes;    // descendants of root not under a deeper chain's root, parents first
    };
    struct Collider {
      size_t sourceIndex = 0;
      int bone = -1;
      glm::vec3 offset{0.0f};
      glm::vec3 tail{0.0f};
      float radius = 0.1f;
    };
    const MeshAnimation *animation = nullptr;
    uint32_t meshHandle = 0;
    size_t nodeCount = 0;
    std::vector<SpringChain> cachedChains;
    std::vector<SpringCollider> cachedColliders;
    std::unordered_set<std::string> warnedMissing;
    std::vector<Chain> chains;
    std::vector<Collider> colliders;
    glm::vec3 lastEntityPos{0.0f};
    float accumulator = 0.0f;
    bool initialized = false;
    bool needsReset = false;
    bool seen = false;
  };
  std::unordered_map<Entity, SpringState> m_springStates;
  static void prepareSpringBones(SpringState &state, const SpringBones &component, const MeshAnimation &animation,
                                 uint32_t meshHandle);
  void applySpringBones(const PoseJob &job, std::vector<NodePose> &pose, PoseScratch &scratch) const;

  std::unordered_map<Entity, std::vector<glm::mat4>> m_joints;
  std::unordered_map<Entity, std::vector<glm::mat4>> m_nodeGlobals;

  struct PreviewPose {
    std::string clip;
    float time = 0.0f;
  };
  std::unordered_map<Entity, PreviewPose> m_previews;
};
