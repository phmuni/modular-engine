<!-- Written by tools/generate_api_docs.py from src/components: edit the comments there, not this file. -->

# Components

The values of each component. Scene and prefab files use the same names (`"RigidBody": { "mass": 2 }`), the editor's Properties panel shows them, and C++ reads them with `engine.get<RigidBody>(entity)`.

## AnimationStateMachine

Drives an entity's Animator from a state machine: states that play a clip (or a blend of clips by a parameter), parameters the game sets, and transitions between states that cross-fade. The machine itself is a JSON file (see systems/animation/animationGraph.h and docs/animation.md); this component holds which file, the parameter values and where the machine is. The AnimationSystem runs it each frame, before it poses the skeleton.

```cpp
std::string path; // the definition, relative to assets/ ("animators/character.json")
// Parameters by name. A bool is 0 or 1, a trigger is 1 until a transition that waits for it fires. Saved in scenes;
// a name the file does not declare is dropped when the machine starts.
std::map<std::string, float> params;
// Runtime, not saved: the state it is in ("" until it starts, which enters the file's default), the seconds of clip
// time spent in it (what a transition's exitTime is measured against), and whether GameEntity::play took the
// Animator over (the machine goes on running but stops driving it until it changes state)
std::string state;
float stateTime = 0.0f;
bool manual = false;
// Runtime, not saved: whether the state's clock has moved since it was entered. Its first move counts the clip's very
// start as crossed, so an animation event at 0 fires; see AnimationSystem and docs/animation.md, "Animation events".
bool clockMoved = false;
// Runtime, not saved: where each of the file's layers is, in the file's order (matched to the file by name)
struct LayerState {
  std::string name;
  std::string state;
  float stateTime = 0.0f;
  // What the layer plays: the clip, its blend, and the crossfade out of the one before. It stays on the clip it
  // played while the layer fades out to an empty state.
  Animator playback;
  std::string reference; // the clip an additive layer measures its clip against, when its state names one
  // How much of the layer shows, 0 to 1: it rises while the layer enters a state that plays something and falls
  // while it enters an empty one, over the transition's fade
  float presence = 0.0f;
  float presenceTarget = 0.0f;
  float presenceRate = 0.0f;    // per second
  float effectiveWeight = 0.0f; // the layer's weight times its presence, as of the last frame
  bool clockMoved = false;      // as for the base's, above
};
std::vector<LayerState> layers;
```

## RootMotion

What a playback does with the horizontal movement of its clip's root bone (see docs/animation.md, "Root motion"): `enabled` takes it out of the pose and gives it to the character instead, times `scale`; `rotation` does the same with the root's turn about the vertical axis. Set by a state machine's states (`"rootMotion"`) or by a manual play.

```cpp
bool enabled = false;
float scale = 1.0f;
bool rotation = false;
```

## ClipShare

A clip of a blend, with how much of the pose is its own (a blend's shares add up to 1)

```cpp
std::string clip;
float share = 0.0f;
float speed = 1.0f; // its own pace: at 2 its cycle counts as half as long in the length of the blend's
```

## Animator

Plays a clip of the entity's animated model (glTF animations). GameEntity::play switches clips with a crossfade; the AnimationSystem advances `time` and poses the skeleton each frame.

```cpp
std::string clip; // the clip playing, by name; empty: the model's first
float time = 0.0f; // seconds into it
float speed = 1.0f; // 2: twice as fast, negative: backward
bool loop = true;
bool playing = true; // a clip that does not loop stops (playing = false) at its end
// Runtime, not saved: a state's "time" parameter moves it, and `speed` is only what this frame takes to get there
bool driven = false;
RootMotion rootMotion; // runtime, not saved: set by the machine's state or by a manual play
// The clips mixed (set by the AnimationStateMachine for a state that blends by parameters), `clip` among them: the
// first. While there are any, even one, `time` is how far along the cycle they are, 0 to 1, so that they stay in step
// whatever their lengths. Not saved.
std::vector<ClipShare> blend;
// Crossfade (set by GameEntity::play): the clip it is fading out, where that one was, and how far along
std::string fadeFrom;
float fadeFromTime = 0.0f;
float fadeElapsed = 0.0f;
float fadeDuration = 0.0f;
// What the fade-out source is besides `fadeFrom`, so it plays on as it was (all of it runtime, not saved): the clips
// and shares when it was a blend (then `fadeFromTime` is a phase, like `time`), its own speed and loop, and whether
// it is a frozen pose instead (a fade that was interrupted fades out the pose that was on screen; the AnimationSystem
// keeps that pose)
std::vector<ClipShare> fadeFromBlend;
float fadeFromSpeed = 1.0f;
bool fadeFromLoop = true;
bool fadeFromFrozen = false;
RootMotion fadeFromRootMotion; // the fade-out source's, which keeps moving the character while it fades
```

## AudioSource

Audio source component: a sound attached to an entity, positioned at its Transform when spatial.

```cpp
std::string path; // WAV, MP3 or FLAC; relative paths resolve from the executable's folder like models do
float volume = 1.0f;
float pitch = 1.0f;
bool loop = true;
bool spatial = true; // follows the entity's Transform and fades with distance from the camera
bool playing = true; // set to start or stop it; a sound that does not loop sets it back to false when it ends
bool occlusion = true; // walls between the listener and a spatial source muffle it
// Set by game code (GameEntity::playAudio and friends) for AudioSystem to act on; not saved in scenes
bool paused = false; // held where it is while true (and `playing`); false again continues from there
bool rewind = false; // go back to the start at the next update, which clears it
// Distance fade (spatial only): full volume up to minDistance, quieter beyond it, no further change past maxDistance.
// Positioned one-shots (GameSound::playAt) use these defaults too.
float minDistance = 10.0f;
float maxDistance = 100.0f;
float rolloff = 1.0f;
uint32_t voice = 0; // owned by AudioSystem
```

## Behavior

A behavior tree that decides what the entity does (see systems/ai/behaviorTree.h and docs/ai.md): the file, and this entity's own values for the ones the tree reads by name ("$speed"). Where the tree is, and what it remembers, live in the BehaviorSystem and are not saved.

```cpp
std::string path; // relative to the assets folder: "ai/guard.behavior.json"
bool enabled = true;
// What its memory starts with
std::map<std::string, ScriptValue> values;
```

## Camera

Camera component data for view and projection.

```cpp
glm::vec3 position{0.0f, 0.0f, 0.0f};
glm::vec3 front{0.0f, 0.0f, -1.0f};
glm::vec3 up{0.0f, 1.0f, 0.0f};
glm::vec3 worldUp{0.0f, 1.0f, 0.0f};
bool isRelative = false;
float yaw = 0.0f;
float pitch = 0.0f;
float moveSpeed = 3.0f;
float mouseSensitivity = 1.0f;
float smoothFactor = 9.0f;
float fov = 90.0f;
float viewDistance = 100.0f; // how far it sees, in world units
// How far the sun's shadows go. They are drawn with the same detail in all, so farther is less sharp up close.
float shadowDistance = 80.0f;
float aspectRatio = 16.0f / 9.0f;
// After changing yaw or pitch by hand: points front along them (yaw 0 looks down -Z, positive pitch looks up)
void updateFront();
// Places the camera at `from`, facing `target` (yaw and pitch follow, so the free camera continues from there). `up`
// is what the top of the screen points at, for a camera that rolls (banking, a ship upside down); it is kept as
// given, so it can sit off the view direction (along it, the view falls back to viewUp's). The overload without it is
// the world's up.
void lookAt(const glm::vec3 &from, const glm::vec3 &target);
void lookAt(const glm::vec3 &from, const glm::vec3 &target, const glm::vec3 &upDirection);
// The up the view is built with: `up`, unless it is (nearly) along the view direction, which has no roll to give;
// then the world's up, and looking straight up or down the up a camera turned from there would have
glm::vec3 viewUp() const;
```

## CameraRig

Camera follow: put it on the active camera's entity to have the camera trail another entity. CameraSystem moves the camera after physics and the game's update, so it does not jitter behind a character. Engine::camera().follow adds one; scene files keep it and the Properties panel edits it.

The free camera (Settings) switches the rig off, like it does for GameCamera::lookAt, and a lookAt called in a frame wins over the rig for that frame (the rig then picks up from where the camera was left).

```cpp
// What it follows, by Name (entity numbers change from run to run, names survive a scene file). Empty: nothing.
std::string target;
// Where the camera sits from the target: x to its right, y up, z behind it
glm::vec3 offset{0.0f, 4.0f, 7.0f};
float lookAhead = 0.0f; // the camera looks this far in front of the target, along its facing
float positionSmoothing = 0.0f; // seconds the camera takes to catch up with where it should be; 0: stays rigid
float rotationSmoothing = 0.0f; // the same for the target's facing and the point looked at
bool followRotation = true; // the offset turns with the target (behind it); off: the offset is in world axes
// Comes closer when a wall (a static or kinematic body, or terrain) is between the target and where it should be, at
// once, and goes back smoothly when it is clear. Characters and loose things do not move it.
bool avoidWalls = false;
// Orbit: turn around the target with the mouse (while the cursor is captured, or the right button is held) and
// the gamepad's right stick, on top of the target's own facing
bool orbit = false;
float orbitSensitivity = 0.15f; // degrees per pixel of mouse movement
float orbitSpeed = 120.0f; // degrees per second at full stick
// Lock-on (GameCamera::lockOn): the camera keeps a target in view from behind the followed entity. lockOn() with
// no target picks, among the entities tagged `lockTag` within `lockRange` of the followed one and in sight, the one
// nearest the middle of the screen. While locked, a quick mouse flick or the right stick pushed to a side switches
// to the next one that way (instead of orbiting). It lets go by itself when the target is gone, loses the tag,
// gets farther than `lockBreakRange`, or stays out of sight (behind a wall) for `lockLostSight` seconds.
std::string lockTag = "lockable";
float lockRange = 15.0f;
float lockBreakRange = 20.0f;
float lockHeight = 0.5f; // the point looked at, this far above the target's position (a character's: its middle)
float lockLostSight = 2.0f; // seconds
// Runtime state, not saved
Entity targetEntity = -1;
std::string resolvedName; // the `target` that targetEntity was found for
bool primed = false; // false: the next update puts the camera right where it should be
float retryTimer = 0.0f; // between searches for a target that is not there
float yaw = 0.0f; // the facing the camera follows (degrees), smoothed
glm::vec3 focus{0.0f}; // the point looked at, smoothed
glm::vec3 position{0.0f}; // where the camera is, smoothed (before avoidWalls)
float reach = 1.0f; // avoidWalls: how much of the way from the target to `position` it goes
float orbitYaw = 0.0f;
float orbitPitch = 0.0f;
Entity lockEntity = -1; // the lock-on target, -1 for none
Entity lockFollower = -1; // what the rig followed when it locked: following another lets go
bool lockByTag = true; // picked by its tag: losing it lets go (a target given by hand needs none)
float lockUnseen = 0.0f; // seconds the target has been out of sight
float lockFlick = 0.0f; // mouse movement sideways, fading, toward a switch
bool lockStickArmed = true; // the stick came back to the middle since the last switch
float lockCooldown = 0.0f; // seconds before a flick can switch again (one flick, one switch)
```

## CharacterController

A character that walks on what physics bodies make up: an upright capsule that stays on the ground, climbs slopes up to maxSlope and steps up stairs up to stepHeight, is pushed by nothing and pushes dynamic bodies, which land on it and bump into it (physics raycasts pass through it). Its Transform is the capsule's middle. Each frame the game sets `move` (and `jump` to jump); PhysicsSystem moves it and fills in `onGround` and `velocity`.

```cpp
// The capsule's size before the Transform's scale (see characterCapsule): what it is in the world at scale 1
float radius = 0.35f;
float height = 1.8f; // total, both round ends included
float maxSlope = 50.0f; // degrees
float stepHeight = 0.35f;
float gravityScale = 1.0f;
// The collision layer it is on, by name (see CollisionLayers): it walks through what its layer does not collide with
std::string layer = "default";
// In: the horizontal velocity it wants this frame (world units per second; y is ignored), and a jump speed
// (used, then reset to 0, when it stands on the ground)
glm::vec3 move{0.0f};
float jump = 0.0f;
// Out, after each update
bool onGround = false;
glm::vec3 velocity{0.0f};
```

## Collision

AABB collision component.

```cpp
glm::vec3 min{-0.5f, -0.5f, -0.5f};
glm::vec3 max{0.5f, 0.5f, 0.5f};
bool isStatic = false;
// The collision layer it is on, by name (see CollisionLayers): boxes on layers that do not collide never overlap
std::string layer = "default";
```

## Cubemap

Cubemap: a static capture of what is around a point, which lights the things inside its box with that instead of the sky. Without one, an interior is lit and reflected by the sky outside it; a probe in the room gives it the room's own light and reflections (the walls, the lamps), which is what a metal ball in it should show.

Put it on an entity with a Transform. The probe sees from the entity's position; its box is centered there, world units, aligned to the world axes (the entity's rotation and scale do not turn or stretch it). Things whose bounds overlap the box are lit by it, up to 4 probes at once; towards the box's edges it fades into the sky (or the next probe) over `blendDistance`. The capture is of the first bounce only: the sky, the lights and the geometry as lit by them, but not other probes. It is static, taken when the scene loads (or read from the baked file) and again only on request (GameEntity::refreshCubemap, the editor's Bake), never per frame.

The result (pre-filtered reflections and the diffuse light as spherical harmonics) is baked to a file under assets/probes/, whose path `bakedPath` keeps. A probe with no file, or one that cannot be read, is captured when its scene loads instead.

```cpp
glm::vec3 size{10.0f}; // the influence box, full extents in world units, centered on the entity
float blendDistance = 1.0f; // how far inside the box's edges the probe fades from nothing to full effect
float intensity = 1.0f; // multiplies what the probe gives, on its own: the Skybox's environmentIntensity
// scales the sky's light, not the probe's
bool boxProjection = true; // reflections are corrected for the box, so a wall appears where it is (parallax)
int resolution = 128; // size of a face of the capture: 64, 128 or 256 (the stored reflections are 128 anyway)
std::string bakedPath; // the baked file, relative to assets/ like other assets; empty: not baked
// The sizes `resolution` can take
static int clampResolution(int value);
```

## Decal

Decal: a picture stuck on the surfaces around a place, like dirt, a crack or a poster. It goes down the entity's own Y onto the terrain and the models inside its box (including animated ones, bending with their bones; one that moves while the game runs takes its part along), following their shape, and is lit as they are. The box is centered on the entity, and its Transform turns and stretches it. Games stick them on while they run (bullet holes, blood) with Engine::addDecal, which takes these fields too.

```cpp
enum class DecalBlend {
  Lit,      // painted over it by its alpha, with a roughness and a normal map of its own
  Multiply, // darkens what is there (white changes nothing): stains, soot, blood that keeps the surface's look
};
```

```cpp
std::string texture; // relative to assets/; none: just the color. Transparent at its borders, for a soft edge.
std::string normalMap; // likewise
glm::vec3 color{1.0f}; // times the texture
float opacity = 1.0f;
glm::vec2 size{1.0f}; // world units along the entity's X and Z (the picture's right, and its bottom)
float depth = 1.0f; // of the box, along the entity's Y: surfaces this near are painted
float maxAngle = 70.0f; // degrees a surface can be turned away and still be painted
DecalBlend blend = DecalBlend::Lit;
float roughness = 0.9f;
float metallic = 0.0f;
```

## FarModel

A simple stand-in for a group of models seen from far away (a village, a castle): one mesh with few triangles and one texture, so one draw instead of hundreds. EngineEditing::bakeFarModel makes it, as the entity's own Model; it is drawn instead of what it stands for when the camera is far, and also while the streaming area those are in is not loaded.

```cpp
// What it stands for: the static models of this streaming area (its scene file), or, with none, those under this
// entity's parent; without a parent, all the ones of the scene it is in
std::string area;
float distance = 150.0f; // how far from the camera it takes their place
float detail = 0.1f; // how much of their triangles it keeps, 0 to 1
int textureSize = 1024; // of its texture, along its longest side
// The file made (relative to assets/; empty: not yet), and what it was made of, to tell when that has changed
std::string bakedPath;
uint64_t bakedHash = 0;
bool shown = false; // in the last frame; not saved
```

## GravityLens

Gravitational lens: bends the light of particles behind the entity, as a point mass would.

```cpp
float schwarzschildRadius = 1.0f; // world units; sets the lensing strength
float maxMagnification = 6.0f; // caps the brightening of images near the Einstein ring
```

## Hidden

## HitboxOptions

Options for GameEntity::setHitbox / GameEntity::setHitbox; omitted endpoints are fitted along the entity's Model

```cpp
std::optional<glm::vec3> start;
std::optional<glm::vec3> tip;
std::optional<float> radius;
bool characters = true; // hit CharacterControllers (enemies, the player) as well as RigidBodies
std::vector<std::string> layers; // collision layers to hit (empty: all layers)
Entity ignore = -1; // extra entity to skip (the weapon's own parent hierarchy is always skipped)
```

## Hitbox

A capsule along a weapon (from `start` to `tip` in the entity's space, scaled by its Transform) that sweeps through the physics world while a swing's damage window is open, hitting each target at most once per swing.

Set it with GameEntity::setHitbox (or GameEntity::setHitbox) and call GameEntity::sweep(active) each frame: while `active` is true it sweeps from the blade's previous pose to its current one (both translation and rotation) and returns the targets hit for the first time in this swing; when `active` goes false, the swing ends and the next window can hit them again.

```cpp
glm::vec3 start{0.0f};
glm::vec3 tip{0.0f, 1.0f, 0.0f};
float radius = 0.15f;
bool characters = true;
std::vector<std::string> layers;
Entity ignore = -1;
// Runtime state of the current swing (not saved in scenes)
bool active = false;
bool hasPrevious = false;
glm::vec3 previousWorldStart{0.0f};
glm::vec3 previousWorldTip{0.0f};
std::vector<Entity> struck;
// What the last sweep covered, in world space (for the editor's "Show hitboxes" view)
glm::vec3 sweptFromStart{0.0f}, sweptFromTip{0.0f}, sweptToStart{0.0f}, sweptToTip{0.0f};
float sweptRadius = 0.0f;
```

## HurtboxBone

What one bone has of its own

```cpp
std::string bone;
bool enabled = true; // off: weapons pass through it (a bone behind a shield, a part that is gone)
// With `custom`, a capsule set by hand in place of the fitted one: its ends in the bone's own space (as the model
// file has it, turned and moved with the bone) and its radius, in the model's units
bool custom = false;
glm::vec3 start{0.0f};
glm::vec3 tip{0.0f};
float radius = 0.1f;
```

## Hurtboxes

Hurtboxes (docs/characters.md, "Hurtboxes"): weapons (Hitbox sweeps) hit a capsule on each bone of the entity's animated model, posed by the animation or by its limp body, instead of its CharacterController's capsule or its body, and the hit says which bone (SweepHit::bone). The capsules are fitted to the mesh around the bones; this holds only what differs from that. No physics bodies are made for them: the capsules are tested against the swept blade.

It sits on the character (the entity with the CharacterController) or on its model; the one nearer to the model wins. Without a character (an animal with a RigidBody), on the entity that has the body, the model's own or one above it.

```cpp
float scale = 1.0f; // how thick all of them are, against their fit (or the radius set by hand)
std::vector<HurtboxBone> bones;
const HurtboxBone *find(const std::string &bone) const;
// The bone's entry, added when it has none
HurtboxBone &edit(const std::string &bone);
```

## Joint

A physics joint (a Jolt constraint) between this entity's body and another's, or the world: a door on its hinge, a wall spun by a motor, an elevator on a rail, a pendulum, two parts welded together. See PhysicsSystem.

Put it on an entity with a RigidBody (normally a dynamic one: that is the body the joint moves). `target` names the entity it is joined to, which needs a RigidBody of any type too; empty joins it to the world (a fixed point). A body that a joint holds still collides with everything else, so a wall turned by a hinge motor is stopped by a pillar in its way instead of passing through it. One joint per entity: for a chain, give each link a joint to the one before.

Angles are in degrees and everything is relative to how the two bodies stand when the joint is built (the scene loads, the component is added or changed): a hinge's angle and a slider's position are 0 there. So limits are [-180, 0] to [0, 180] degrees for a hinge and min &lt;= 0 &lt;= max for a slider, around that starting pose.

```
Hinge    turns about `axis` through `anchor`, like a door or a wheel. Limits and motor are in degrees.
Slider   moves along `axis` only, like a drawer or an elevator. Limits and motor are in world units.
Fixed    welds the two bodies in the pose they have when it is built.
Distance keeps `anchor` (on this entity) and `targetAnchor` (on the target) between minDistance and maxDistance
         apart: a rod (both equal), a rope (min 0) or, with the spring, a bungee.
Configurable  six degrees of freedom, each locked, limited or free (Unity's ConfigurableJoint): a ball joint, a
         shoulder with a cone of play, a cart that slides on a plane. In the joint's frame at `anchor`: X along
         `axis`, Y along `secondaryAxis` (made perpendicular to it), Z their cross. Its rotation about X is a
         twist, about Y and Z a swing. No motor; the spring softens the position limits.
```

Any joint can break: past breakForce (N) or breakTorque (N\*m) its constraint goes away for good, the bodies come apart and the entity's script hears onJointBroken(self, force, torque). Setting the joint again (or a change to it) builds it again.

```cpp
enum class JointType { Hinge, Fixed, Distance, Slider, Configurable };
enum class JointAxis { Locked, Limited, Free };
enum class JointMotor { Off, Velocity, Position };
```

```cpp
JointType type = JointType::Hinge;
// The Name of the entity it is joined to (the lowest entity number when several share it); empty: the world. It is
// looked up again when the name changes or the entity is destroyed. Until the target exists and has a RigidBody
// nothing is built (a warning is logged once).
std::string target;
// The pivot (hinge), or where the joint is attached (distance), in this entity's own space, scaled by its Transform
// like a body's shape. The target's side is at the same world point, except for a distance joint (see targetAnchor).
glm::vec3 anchor{0.0f};
// The other end of a distance joint: in the target's own space (scaled like `anchor`), or a point in the world when
// `target` is empty. Not used by the other types.
glm::vec3 targetAnchor{0.0f};
// The hinge's turning axis, or the slider's direction, in this entity's own space; not used by fixed and distance
glm::vec3 axis{0.0f, 1.0f, 0.0f};
// Hinge and slider: stop at min and max (degrees / units, relative to the pose the joint was built in)
bool limits = false;
float min = -90.0f;
float max = 90.0f;
// Distance: how far apart the two points stay. Both 0: the distance they are at when the joint is built.
float minDistance = 0.0f;
float maxDistance = 0.0f;
// The motor of a hinge or slider. Velocity: keeps `motorSpeed` (deg/s, units/s) up. Position: goes to `motorTarget`
// (deg, units) and holds it, as a spring (see below). Both are limited by maxMotorForce, so a motor pushing against
// something that does not give (a pillar, a closed gate) STALLS at that force instead of crushing it or driving the
// bodies through each other.
JointMotor motor = JointMotor::Off;
float motorSpeed = 0.0f;
float motorTarget = 0.0f;
// N*m for a hinge, N for a slider. Finite on purpose (an unlimited motor is what makes a joint explode when it is
// blocked): 100000 is ten times the weight of a tonne, enough to turn a heavy door or lift an elevator car at the
// default density (1000 kg per cubic unit) while a body in the way, which the solver resists far harder with its
// contacts, still wins. Lower it for a weak motor, raise it for a very heavy mechanism. It also caps what a position
// motor's spring pulls with: a stiff spring on something heavy then swings past its target before it settles, so a
// heavy mechanism that must hold a pose wants a higher limit (or a lower frequency).
float maxMotorForce = 100000.0f;
// The spring. For a hinge or slider it is the position motor's: it pulls toward motorTarget with this stiffness
// (frequency, Hz) and damping (0: it oscillates, 1: it settles without overshoot). A door that swings back shut is
// motor Position, target 0 and a low frequency (1 to 3 Hz); a very low one is a weak spring that gives way to pushes.
// 0 here means a stiff 10 Hz, since a position motor always needs some spring. For a distance joint they soften
// the min/max limits instead (a rope that stretches, a bungee); 0 keeps them hard. Not used by a velocity motor.
float springFrequency = 0.0f;
float springDamping = 1.0f;
// Whether the two joined bodies collide with each other (like Unity's "Enable Collision"). Off by default: they
// overlap at the joint, and a door and its frame would fight there.
bool collideConnected = false;
// Configurable: the frame's Y direction (in this entity's own space; made perpendicular to `axis`), and what moving
// along and turning about X, Y and Z do. Position limits are units from the anchor; rotation limits degrees, from
// -180 to 180 (a swing's Y and Z limits together make a pyramid around X). Default: a ball joint, the position
// locked and the rotation free.
glm::vec3 secondaryAxis{1.0f, 0.0f, 0.0f};
JointAxis linearX = JointAxis::Locked, linearY = JointAxis::Locked, linearZ = JointAxis::Locked;
JointAxis angularX = JointAxis::Free, angularY = JointAxis::Free, angularZ = JointAxis::Free;
glm::vec3 linearMin{-1.0f}, linearMax{1.0f};
glm::vec3 angularMin{-45.0f}, angularMax{45.0f};
// Breaking: past this force (N) or torque (N*m) held in one physics step, the joint breaks. 0: it never does. Read
// every step, so changing them does not build the joint again.
float breakForce = 0.0f;
float breakTorque = 0.0f;
// Whether the live fields are the same too
bool sameMotor(const Joint &o) const;
```

## Light

Light component supporting directional, point, and spot lights.

Like Unity's, Godot's and Unreal's lights, it is placed and aimed by its entity: `position` and `direction` are LOCAL, relative to the entity's Transform, so turning the entity (or a parent it follows) turns the light. World direction = R \* direction and world position = Transform.position + R \* position, with R the Transform's rotation (see components/lightPlacement.h). A spot light on a child entity is a headlight or a torch. Light colors are authored in sRGB; there is no per-light ambient (the fill comes from the sky, see Skybox, and the scene's ambient: GameGraphics::setAmbient).

```cpp
enum class LightType { Directional, Point, Spot };
enum class LightMode { Realtime, Mixed, Baked };
enum class LightFlicker { None, Torch, Pulse, Faulty, Script };
```

```cpp
LightType type = LightType::Point;
glm::vec3 position{0.0f, 0.0f, 0.0f}; // local offset from the entity
glm::vec3 direction{0.0f, -1.0f, 0.0f}; // local; directional and spot lights shine along it (default: down)
glm::vec3 color{1.0f, 1.0f, 1.0f};
float intensity = 1.0f;
// Point and spot lights: how far the light reaches, in world units. Its brightness falls off like the inverse square
// of the distance (softened near the light: a core 1/25 of the range wide) and is windowed to exactly 0 at `range`
// (see lightAttenuation in clusteredLights.h). Directional lights ignore it.
float range = 25.0f;
float cutOff = glm::cos(glm::radians(12.5f));
float outerCutOff = glm::cos(glm::radians(17.5f));
// Point and spot lights: render a cube shadow map (up to EngineConfig::MAX_POINT_SHADOWS lights at once).
// Directional lights: one casts the sun shadow, the first with this on (LightSystem::shadowSun); none, no sun shadow.
// Off by default, but on for a directional light made by Light::directional or read from a file without the key.
bool castShadows = false;
LightMode mode = LightMode::Realtime;
LightFlicker flicker = LightFlicker::None;
float flickerSpeed = 1.0f;
float flickerAmount = 0.4f; // how much of the light it takes away at most, from 0 to 1
float dimmer = 1.0f; // times the intensity; 0 is off. For the game to change (the intensity is what is baked)
float shadowRange = 25.0f; // world units; nothing beyond it casts or receives this light's shadow
// Named constructors, so a light reads as what it is. `direction` is local to the entity (see above). Spot angles are
// in degrees (the half-angles where the light starts to fade and where it ends); chain withShadows() on point and
// spot lights for a cube shadow map and withRange() to set how far a point or spot light reaches.
static Light directional(glm::vec3 direction, glm::vec3 color = glm::vec3(1.0f), float intensity = 1.0f);
static Light point(glm::vec3 color = glm::vec3(1.0f), float intensity = 1.0f);
static Light spot(glm::vec3 direction, glm::vec3 color, float intensity, float innerDegrees, float outerDegrees);
Light withRange(float worldUnits) const;
Light withShadows(float worldUnits = 25.0f) const;
```

## LightProbeVolume

Light probe volume: a box with a grid of points that remember the light reaching them, baked in the editor (Lighting > Bake Lighting) from the static models (Model::staticMode) and the mixed and baked lights (Light::mode). Everything inside the box but the lightmapped models (Lightmap) takes its ambient light from the points around it: the light that bounced off the walls, the sky seen through a window, and all of the baked lights' when the scene has a lightmap. Without a baked file it does nothing.

Put it on an entity with a Transform: the box is centered there, in world units, aligned to the world axes (the entity's rotation and scale do not turn or stretch it). Reflections are the Cubemap component's.

```cpp
glm::vec3 size{10.0f, 4.0f, 10.0f};
float spacing = 2.0f; // distance between the points, about: they are spread evenly from face to face
float blendDistance = 1.0f; // how far inside the box's faces it fades from nothing to full strength
float intensity = 1.0f;
std::string bakedPath; // relative to assets/ like other assets; empty: not baked
static constexpr int kMaxPerAxis = 64;
static constexpr int kMaxPoints = 4096;
// Points along each axis, at least 2; a spacing too fine for kMaxPoints is widened
static glm::ivec3 pointCounts(const glm::vec3 &size, float spacing);
glm::ivec3 pointCounts() const;
```

## Lightmap

Lightmap: on any entity of a scene, says that the scene's static models (Model::staticMode) get lightmaps when the lighting is baked (Engine::bakeLighting), and how. A lightmap is a texture holding the light each spot of a surface gets: what the mixed lights bounce and all of what the baked ones give (LightMode), with where the mixed lights' shadows fall. Without one, the bake only fills the light probe volumes, and baked lights shine as real-time ones.

```cpp
float texelsPerUnit = 4.0f; // resolution: texels along a world unit (Model::lightmapScale multiplies it)
int samples = 256; // light paths per texel: more is smoother and slower
int bounces = 3;
float intensity = 1.0f;
std::string bakedPath; // relative to assets/ like other assets; empty: not baked
```

## Model

Model component referencing a mesh and its materials.

```cpp
enum class OccluderMode {
  Auto,   // large, opaque, static (no body or a static one) models on screen
  Always, // whenever it is opaque and drawn from its own triangles (not skinned, no custom shader): a moving platform
  Never,  // never, however large
};
enum class StaticMode { Auto, Yes, No };
enum class ImpostorMode { Auto, Yes, No };
enum class FarState : uint8_t {
  None,
  StoodInFor,  // a far model is drawn instead of it
  StandIn,     // it is that far model
  StandInAway, // it is one that is not drawn now: what it stands for is
};
```

```cpp
uint32_t meshHandle{0};
std::vector<uint32_t> materialHandles{};
float opacity{1.0f};
// Drawn at a coarser level of detail when it is far enough that the difference is under a pixel (see Mesh::lodCount);
// false keeps it at its full detail
bool lod{true};
// Occlusion culling: what this model hides (Occluder) and whether it is hidden when something in front covers it
// (Occludable; off for things that must always be drawn, whose draw has an effect beyond their own pixels)
OccluderMode occluder{OccluderMode::Auto};
bool occludable{true};
// Whether baked lighting (Engine::bakeLighting) sees this model, so light bounces off it and it blocks light: only
// what never moves should. It can still be moved; the bake just does not follow.
StaticMode staticMode{StaticMode::Auto};
// Static models, in a scene with a Lightmap: its resolution for this one, times the Lightmap's (0: no lightmap; the
// light probes light it, which is enough for something small)
float lightmapScale{1.0f};
// Drawn as a picture when small on the screen; needs `lod`
ImpostorMode impostor{ImpostorMode::Auto};
// Whether it was, in the last frame. Set by the render system; not saved.
bool drawnAsImpostor{false};
// How much of it is the impostor now: between 0 and 1 while one fades into the other
float impostorFade{0.0f};
// Set each frame by the engine; not saved
FarState farState{FarState::None};
// The level it was drawn at in the last frame (0 is full detail). Set by the render system; not saved.
int lodLevel{0};
// Parts hidden on this entity (indexed by submesh, 1 = hidden); empty when every part is shown
std::vector<uint8_t> hiddenParts{};
bool isPartVisible(size_t part) const;
bool hasHiddenParts() const;
void setPartVisible(size_t part, bool visible);
```

## Name

Name component for easy entity identification.

```cpp
std::string name{};
```

## NavAgent

A walker over the navigation map (see NavigationSystem): an entity that goes where it is told, around walls, other agents and the map's corners, steered by Detour's crowd. The game asks with GameEntity::moveTo and reads agentState.

With a CharacterController the agent sets the character's `move` each frame, so gravity, steps, slopes and collisions still apply and the Transform is the capsule's middle (the agent's feet are half the capsule's height below it). Without one the agent moves the Transform itself, along the map's ground, and the Transform is at its feet. While it has somewhere to go the agent owns `move`; when it stops, `move` is 0, and until the first moveTo it leaves `move` alone, so a script can drive the character by hand on an entity that has the component.

These are the saved settings. Where it goes and the crowd's state live in NavigationSystem and are not saved.

```cpp
enum class AgentAvoidance { Off, Low, Medium, High }; // how carefully it steers around other agents: costs more time
enum class AgentState {
  Idle,        // nowhere to go (before the first moveTo, or after stopMoving)
  Moving,      // on its way
  Arrived,     // within stoppingDistance of the target
  Unreachable, // no way to the target: it went to the nearest point it can reach (and is there, or on its way)
};
```

```cpp
float radius = 0.35f;
float height = 1.8f;
float maxSpeed = 3.5f; // units per second
float maxAcceleration = 10.0f; // units per second, per second
// How close to the target counts as having arrived, on the ground
float stoppingDistance = 0.4f;
AgentAvoidance avoidance = AgentAvoidance::Medium;
// How hard it is pushed away from agents next to it, 0 for none (it only goes around them)
float separation = 1.0f;
// Turns toward where it goes (yaw only, `turnSpeed` degrees per second); off leaves the rotation to the game
bool faceMovement = true;
float turnSpeed = 360.0f;
// Goes over NavLinks (see navLink.h); off for one that cannot jump or climb
bool useLinks = true;
```

## NavLink

A way across what the navigation map does not join (Detour's off-mesh connection, Unity's NavMesh Link): a ledge to jump down from, a gap, a ladder. One end is the entity's position, the other is `to`; paths and NavAgents go over it when it is the shorter way.

Each end needs walkable ground within `radius` of it on the ground and about a step in height (the map keeps an agent's radius away from walls and edges, so an end at the very edge still finds it). The far end is in the map's tile of the near one or in a tile beside it: a link of up to 12.8 units always is, at the default cell size.

An agent that comes to a link walks to its end and is taken across by the engine: over an arc (Jump), up a ladder and over its edge (Climb, see LadderWay) or straight (Walk), through anything in the way and without gravity. Its script hears onNavLink(self, link, "start") as it leaves the ground and "end" as it is over, to play the animation. With `manual` the script sets the entity's position itself in between (gravity does not pull it either, and a character's `move` does nothing) and says when it is done (GameEntity::finishNavLink).

A Climb link is a ladder for the player's character too, one with no NavAgent: GameEntity::climb gets on it, at the speed the game gives (setClimbSpeed), and the same events and finishNavLink go with it. It needs no navigation map.

```cpp
enum class NavLinkType { Jump, Climb, Walk };
```

```cpp
NavLinkType type = NavLinkType::Jump;
glm::vec3 to{0.0f, 0.0f, -3.0f}; // the far end, in the entity's own space (it turns and scales with the entity)
bool bidirectional = true; // off: only from the entity to `to` (a ledge too high to climb back)
float radius = 0.6f; // how far from each end the walkable ground may be
float jumpHeight = 0.5f; // Jump: how far above the higher end the arc goes
float ledge = 1.0f; // Climb: the last of the way, on the level over the top's edge (see LadderWay)
float duration = 0.0f; // seconds the crossing takes; 0 works it out (see navLinkSeconds)
bool manual = false; // the script carries the agent across
bool enabled = true; // off: no path goes over it
```

## AttachOptions

Options for attaching an entity to a skeleton bone (GameEntity::attachTo, GameEntity::attachTo)

```cpp
glm::vec3 offset{0.0f}; // relative to the bone
glm::vec3 rotation{0.0f}; // degrees, Y-X-Z
std::optional<glm::vec3> scale;
bool keepWorld = false; // true: keep its current place in the world instead of snapping to the bone
```

## Parent

Makes an entity follow another one: a wheel on a car, a lamp on a post, a weapon in a hand.

The entity's Transform stays its place in the world, so everything that reads Transforms works on children as on any entity. Each frame the TransformSystem sets it to the parent's transform combined with `local`, the child's position, rotation and scale relative to the parent. Either side can be changed: moving the child's Transform (the editor's gizmo, game code placing it in the world) updates `local`; changing `local` moves the child.

Set it with GameEntity::setParent (or EntityBuilder::withParent), not by adding the component: those keep the child where it is, refuse loops, and fill in the bookkeeping below. Destroying a parent destroys its children.

```cpp
Entity entity = -1;
std::string bone; // skeleton node of `entity`'s Model (empty: follows `entity` itself)
Transform local; // relative to the parent (or to `bone`, when `bone` is not empty)
// What the TransformSystem last wrote, to tell which side changed since
Transform lastWorld;
Transform lastLocal;
Transform lastParent;
glm::mat4 lastAnchor{1.0f};
bool wasBone = false;
int cachedNode = -2; // -2: not looked up yet, -1: missing, >= 0: node in Skeleton::nodes
uint32_t cachedMesh = 0;
std::string cachedBone;
bool warnedMissingBone = false;
```

## ParticleEmitter

Particle emitter component for creating and managing particle systems.

```cpp
enum class EmissionShape {
  Cone = 0,
  Sphere = 1,
  Box = 2,
  Ring = 3, // flat annulus on the XZ plane (accretion disks, planetary rings)
};
```

```cpp
float emitRate = 10.0f;
EmissionShape emissionShape = EmissionShape::Cone;
bool emitTangentially = false;
float tangentVariance = 0.0f;
float particleLifetime = 2.0f;
float speed = 2.0f;
float speedVariance = 0.5f;
float size = 0.15f;
float sizeDecay = 1.0f;
glm::vec3 gravity = glm::vec3(0.0f, -1.0f, 0.0f);
glm::vec4 startColor = glm::vec4(1.0f, 0.8f, 0.2f, 1.0f);
glm::vec4 endColor = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
glm::vec3 emitDirection = glm::vec3(0.0f, 1.0f, 0.0f);
glm::vec3 offset = glm::vec3(0.0f);
float spread = 0.5f;
float sphereRadius = 1.0f;
bool sphereSurfaceOnly = false; // spawn on the sphere's surface instead of inside it
float ringInnerRadius = 1.0f;
float ringOuterRadius = 2.0f;
float ringThickness = 0.0f; // half-height of the ring along Y
glm::vec3 boxHalfExtents = glm::vec3(1.0f);
int maxParticles = 500;
bool active = true;
bool additiveBlending = true;
bool attractMode = false;
bool attractPointRelative = false;
glm::vec3 attractPoint = glm::vec3(0.0f);
float attractStrength = 0.0f;
float tangentStrength = 0.0f;
float resetRadius = 0.0f;
bool enableRecycling = true;
bool distBasedColor = false;
float colorRadius = 1.0f;
float friction = 0.0f;
float emitAccumulator = 0.0f;
std::vector<Particle> particles;
```

## RagdollSettings

Per-instance ragdoll settings (docs/characters.md, "Ragdoll"): which ragdoll file the character uses, how heavy its bodies are, whether it goes limp as soon as the game runs and how long a get-up blend takes by default. The shape and joints of the bodies come from the model's ragdoll file (assets/ragdolls); this component only changes what differs between two characters that share a model.

It sits on the character (the entity with the CharacterController) or on its model; the one nearer to the model wins. Without it a character still goes limp from script, with the defaults.

```cpp
std::string
    asset; // a ragdoll file under assets/ (e.g. "ragdolls/boss.json") instead of the model's own; empty: the model's
float massScale = 1.0f; // multiplies the mass of every body
bool startLimp = false; // goes limp as soon as the game runs (a corpse placed in the level), not while editing
float blendBack = 0.5f; // seconds the get-up blend takes when ragdoll(false) is given no blendBack
// Runtime state (not saved): whether startLimp has already been carried out for this component
bool started = false;
```

## ReverbZone

A place where sounds echo (Unity's AudioReverbZone): a sphere around the entity's position. While the listener (the active camera) is inside `radius` the sound effects get this reverb in full; over the next `blendDistance` it fades out. Where zones overlap, the higher priority is mixed in over the lower (in equal priority, the nearer). Music is not reverberated. See AudioSystem and systems/audio/audioReverb.h.

```cpp
float radius = 10.0f;
float blendDistance = 4.0f;
int priority = 0;
// The reverb (Freeverb): how big the room sounds and how long it rings (0 to 1), how much the walls soak up high
// tones (0 bright, 1 dull), how loud the echo is next to the sound itself (0 to 1), and how wide it spreads (0 mono,
// 1 full stereo)
float roomSize = 0.6f;
float damping = 0.5f;
float wet = 0.3f;
float width = 1.0f;
// Preset values by name: "room", "hall", "cave", "bathroom" or "small"; false (unchanged) for any other name
bool applyPreset(const std::string &name);
```

## RigidBody

A physics body (Jolt): the entity falls, collides, slides and bounces. See PhysicsSystem.

Static bodies never move (floors, walls, level geometry: Mesh fits them exactly); dynamic ones are moved by the simulation, which writes their Transform; kinematic ones follow their Transform (moved by game code or animation) and push dynamic ones out of the way. The shape is built in the entity's own space and scaled by its Transform.

```cpp
enum class BodyType { Static, Dynamic, Kinematic };
enum class BodyShape {
  Box,
  Sphere,
  Capsule,    // upright: round at both ends
  ConvexHull, // wraps the model's vertices; for dynamic models that are not boxes or balls
  Mesh,       // the model's triangles exactly; static and kinematic bodies only (a dynamic one uses ConvexHull)
};
```

```cpp
BodyType type = BodyType::Dynamic;
BodyShape shape = BodyShape::Box;
// Box: full size; Sphere: diameter (x); Capsule: diameter (x) and total height (y). All zero: from the model's
// bounds, which also places the shape on the model when its origin is not its middle.
glm::vec3 size{0.0f};
float mass = 0.0f; // kg; 0: from the shape's volume (1000 kg per cubic unit, like water)
float friction = 0.5f;
float restitution = 0.0f; // bounciness, 0 to 1
float linearDamping = 0.05f;
float angularDamping = 0.05f;
float gravityScale = 1.0f;
bool lockRotation = false; // only moves, never turns (dynamic)
bool sensor = false; // reports contacts but lets things pass through
// The collision layer it is on, by name (see CollisionLayers): which other layers it hits. Changing it takes effect
// at once, without rebuilding the body.
std::string layer = "default";
```

## Script

A Lua script that gives the entity its behavior (see ScriptSystem). The file defines any of:

```
properties = { speed = 6, color = vec3(1, 0.8, 0.2), label = "coin", enabled = true } -- tunable values
function onStart(self) end                         -- once, before its first update
function onUpdate(self, dt) end                    -- every frame
function onContact(self, other, point, normal) end -- a physics body started touching it
function onContactEnd(self, other) end             -- a physics body that touched it stopped touching
function onOverlap(self, other) end                -- its Collision box overlaps another (every frame)
```

`self` is the entity; fields set on it (self.speed = 5) are its own state, and survive the file being edited and reloaded. Each property is a field of `self` too, starting at the script's value or at this entity's own (see Script::properties). Paths are relative to the assets folder: "scripts/coin.lua".

```cpp
std::string path;
// This entity's values for the script's properties, by name; the ones it does not list keep the script's own.
// Names the script no longer declares stay here (and in the scene file) until the script declares them again.
std::map<std::string, ScriptValue> properties;
```

## Fog

Fog blends what is lit toward a color with distance from the camera (the sky is not fogged, so give the fog the sky's color and distant things fade into it). Particles fade out with it instead, as they are drawn after tone mapping.

```cpp
enum class FogMode {
  Linear,      // clear up to `start`, solid fog from `finish` on
  Exponential, // thickens with distance as 1 - exp(-(distance * density)^2): soft, with no edges
};
```

```cpp
bool enabled = false;
FogMode mode = FogMode::Linear;
bool matchSky = true; // the fog color is the sky's `color`; otherwise `color` below
glm::vec3 color{0.5f, 0.6f, 0.7f};
float start = 10.0f; // Linear: where it begins, in world units from the camera
float finish = 100.0f; // Linear: where it is solid
float density = 0.02f; // Exponential: per world unit
```

## VolumetricFog

Fog that the lights show in (see rendering/volumetricFog.h): shafts of sunlight, cones around lamps. It is another thing than Fog, which only fades what is far into a color and costs nothing; a scene may have both. Whether it is drawn, and how finely, is the player's setting (GameGraphics::setVolumetricFogQuality).

```cpp
bool enabled = false;
glm::vec3 color{1.0f}; // how much of each color of the light it scatters
float density = 0.02f; // per world unit: 0.02 hides most of what is 100 away
float height = 0.0f; // in the world: up to here it is as dense as that...
float falloff = 0.1f; // ...and above it thins out, this fast per unit; 0: the same everywhere
float anisotropy = 0.5f; // how much brighter it is looking toward the light: 0 the same from everywhere, up to 0.95
float distance = 120.0f; // how far from the camera it is drawn
float ambient = 1.0f; // how much of the scene's ambient light it takes
// The same with every value within what can be drawn
VolumetricFog clamped() const;
```

## Skybox

Skybox: the scene's environment: an image drawn behind everything as if infinitely far away, plus the fog and the ambient light that go with the sky. The first Skybox component in the scene is the one in effect; put it on any entity (it does not need a Transform).

The image is an equirectangular panorama (360 by 180 degrees, twice as wide as tall, the usual format of HDRI sites): its center column is straight ahead (-Z) and its top row straight up.

`color` is the sky color the image is cleared to (GameGraphics::setSkyColor sets it on the first Skybox component): with no `path` a plain sky, with one the panorama draws over it.

Fog and ambient are part of this component rather than a component of their own so that "the sky" stays one thing to add, find and save, and so that fog can take the sky's color; a scene file without them loads as before.

```cpp
std::string path; // image file (png, jpg, hdr...), relative to assets/ like other assets; empty: only the color
float intensity = 1.0f; // brightness multiplier; above 1 the brightest stars reach the bloom
float rotation = 0.0f; // degrees around the vertical axis, to turn the panorama
glm::vec3 color{0.0f}; // the background color: black by default
Fog fog;
VolumetricFog volumetricFog;
// Light added to everything lit, from nowhere: color times intensity, shown on the surface's color. 0 (the default)
// adds nothing. Lights have no ambient of their own; this and the sky's lighting are the scene's fill.
glm::vec3 ambientColor{1.0f};
float ambientIntensity = 0.0f;
// Image-based lighting: the sky itself lights what is in the scene (diffuse light and reflections), from the
// panorama, or from `color` evenly when there is no image (so a black sky adds nothing). This scales it; 0 turns it
// off.
float environmentIntensity = 1.0f;
// Ambient occlusion of this scene (see Ssao): how far geometry shades a point (world units) and how dark it makes
// it. Whether it is on at all is the player's and quality setting (GameGraphics::setSsao), not the scene's.
float ssaoRadius = 0.5f;
float ssaoIntensity = 1.0f;
// Screen-space reflections of this scene (see rendering/ssr.h). Off by default. Their quality and resolution are the
// player's (GameGraphics::setSsrSettings), who can also turn them off.
bool ssrEnabled = false;
SsrSceneSettings ssr;
```

## SpringCollider

A sphere (tail == offset) or a capsule (offset to tail) on a bone of the same skeleton, in that bone's space, in the model's units. The bone's scale is not applied to the radius; the entity's scale is.

```cpp
std::string bone;
glm::vec3 offset{0.0f};
glm::vec3 tail{0.0f};
float radius = 0.1f;
```

## SpringChain

A chain: `root` and every skeleton node below it swing. The root itself stays as the animation poses it; only its descendants are simulated (the root is where the chain hangs from, e.g. the cape's top bone under the chest).

```cpp
std::string root;
float stiffness = 1.0f; // how strongly each bone returns to its animated direction (0: none, a rope)
float drag = 0.4f; // 0..1: how much of the velocity is lost each step (1: no swing at all)
glm::vec3 gravity{0, -1, 0}; // world direction times strength, as VRM: added to each step's motion times the step
float radius = 0.02f; // the bones' own thickness against the colliders, in the model's units
bool enabled = true;
```

## SpringBones

Spring bones (docs/characters.md, "Spring bones"): secondary motion for capes, hair, ropes, tails and banners. Each chain hangs from a root bone and simulates all skeleton nodes below it in world space after the animation, pushed out of the component's own sphere and capsule colliders.

```cpp
std::vector<SpringChain> chains;
std::vector<SpringCollider> colliders; // shared by every chain
// 0..1: blend of the simulated pose over the animated one, joint by joint in local space like an animation layer
// (each bone turns that part of the way from its animated rotation toward its simulated one; the tip is not
// placed on the straight line between the two poses)
float weight = 1.0f;
```

## SsrSceneSettings

What belongs to the scene: its Skybox keeps them (Skybox::ssr)

```cpp
enum class SsrQuality { Low, Medium, High }; // 16, 32, 64 ray steps (plus 5 refinement steps)
```

```cpp
float maxDistance = 30.0f; // world units a reflection ray travels
float thickness = 0.3f; // how thick the depth buffer's surfaces are taken to be, in world units
float maxRoughness = 0.5f; // rougher surfaces get no SSR (fully from 0.6 of this down, faded to 0 at it)
float intensity = 1.0f; // 0..1: how much SSR replaces the probes where it found something
static constexpr float kMinMaxDistance = 1.0f;
static constexpr float kMaxMaxDistance = 200.0f;
static constexpr float kMinThickness = 0.01f;
static constexpr float kMaxThickness = 5.0f;
static constexpr float kMinMaxRoughness = 0.0f;
static constexpr float kMaxMaxRoughness = 1.0f;
static constexpr float kMaxIntensity = 1.0f;
// The same settings within their limits; NaN or infinite values return to the defaults.
SsrSceneSettings clamped() const;
```

## SsrSettings

Settings for screen-space reflections (SSR), apart from what draws them (rendering/ssr.h) so that components and serialization can use them alone

All of them: the scene's, and what is the player's, as it depends on the machine and not on the level

```cpp
SsrQuality quality = SsrQuality::Medium;
bool halfResolution = true; // traced at half the render size, then brought up to it with a depth-aware upsample
// The part a scene keeps
const SsrSceneSettings &scene() const;
// The same with the scene's part replaced
SsrSettings withScene(const SsrSceneSettings &scene) const;
SsrSettings clamped() const;
```

## Tags

Tags: a small set of labels on an entity ("enemy", "pickup") for finding groups of entities without a component of their own: Engine::findTagged, GameEntity::hasTag. Saved in scene files and prefabs as a JSON array of strings, and edited in the Properties panel. Case matters; an entity has each tag once.

```cpp
std::vector<std::string> tags;
```

## TerrainLayer

What one of the paints looks like

```cpp
std::string texture; // relative to assets/; none: just the color
std::string normalMap; // likewise
glm::vec3 color{1.0f}; // times the texture
float tile = 4.0f; // world units the texture covers before it repeats
float roughness = 0.9f;
```

## Terrain

Terrain: ground made of a grid of heights, painted with up to four layers. The entity's Transform places its middle (it is never turned or scaled). Drawn by TerrainRenderer, solid through PhysicsSystem; the editor sculpts and paints it (Properties > Terrain).

```cpp
static constexpr int kLayers = 4;
std::string path; // the file with the heights and the paint, relative to assets/
float size = 256.0f; // world units along each side
float height = 80.0f; // from the lowest the ground can go to the highest; new ground is in the middle
std::array<TerrainLayer, kLayers> layers = defaultLayers();
// The heights and the paint. Shared by the copies an undo step or Play keeps: edit() before changing it.
std::shared_ptr<TerrainData> data;
// The data to change: a copy of its own when something else (an undo step) holds it too
TerrainData &edit();
float spacing() const;
static std::array<TerrainLayer, kLayers> defaultLayers();
```

## Trail

A ribbon left behind by an edge that moves: a sword's swing, a projectile, a dash. The edge goes from `start` to `tip` in the entity's space (scaled by its Transform); while `active` it leaves a point every frame, and each fades over `lifetime`. See TrailSystem.

```cpp
glm::vec3 start{0.0f, -0.1f, 0.0f};
glm::vec3 tip{0.0f, 0.1f, 0.0f};
float lifetime = 0.2f; // seconds
glm::vec4 startColor{1.0f, 1.0f, 1.0f, 0.6f}; // at the edge
glm::vec4 endColor{1.0f, 1.0f, 1.0f, 0.0f}; // where it ends
bool additive = true; // glows; false: covers what is behind
bool active = true; // false: leaves no more, and what there is fades
// Runtime state, not saved: oldest first
std::vector<TrailPoint> points;
bool open = false; // the next point goes on with the last ribbon
```

## Transform

Transform component for position, rotation, and scale.

```cpp
glm::vec3 position{0, 0, 0};
glm::vec3 rotation{0, 0, 0};
glm::vec3 scale{1, 1, 1};
```
