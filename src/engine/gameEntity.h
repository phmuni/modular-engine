#pragma once
// The game API's entity handle, and the description engine.create takes. Lua scripts and C++ games use the same
// ones: the Lua `Entity` type is this class (see the bindings in scripting/lua), so what a script does to
// an entity, C++ can too, with the same behavior.
//
// A handle is an engine pointer and an entity number: cheap to copy and to keep, and safe to keep after the entity
// is gone (valid() says; getters then return defaults and setters do nothing).

#include "components/animator.h"
#include "components/characterController.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/joint.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/parent.h"
#include "components/ragdoll.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/springBones.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/customShader.h"
#include "systems/ai/behaviorTree.h"
#include "systems/animation/inverseKinematics.h"
#include "systems/animation/pairOptions.h"
#include "systems/physics/ragdollOptions.h"
#include "systems/scene/teleportOptions.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

class Engine;
enum class TextureSlot;
struct Transform;
struct Light;
struct ParticleEmitter;
struct Trail;

// What GameEntity::canSee looks for
struct SightOptions {
  float range = 20.0f;    // how far it sees, from the eye to the target's position
  float angle = 120.0f;   // the width of its field of view on the ground, in degrees, centered on where it faces
  float eyeHeight = 0.6f; // above its position (a character's position is its middle: this is about head height)
};

struct SweepHit;

class GameEntity {
public:
  static constexpr float kDefaultFade = 0.2f; // seconds an animation takes to blend in (play)

  GameEntity() = default;
  GameEntity(Engine &engine, Entity entity) : m_engine(&engine), m_id(entity) {}

  // The entity number, -1 for an empty handle
  Entity id() const { return m_id; }
  // Whether the entity exists now (not destroyed, not replaced by a scene load)
  bool valid() const;
  // Whether the game created it while it ran (a script's engine.create or spawn, an App's create): it is not
  // part of the scene, so the editor's Save Scene leaves it out and Stop discards it (the game then starts over).
  // What the editor makes (add, duplicate, paste, drop) and what loadScene reads are the scene's; the parts of a
  // runtime prefab are runtime too. Undo and redo keep it. Not in the scene or prefab files.
  bool isRuntime() const;
  explicit operator bool() const { return valid(); }
  friend bool operator==(const GameEntity &a, const GameEntity &b) { return a.m_id == b.m_id; }
  friend bool operator!=(const GameEntity &a, const GameEntity &b) { return a.m_id != b.m_id; }
  // "Entity 12 (Player)", for logs
  std::string describe() const;

  std::string name() const;
  void setName(const std::string &name);

  // Save games (engine/gameProgress.h). saveId: the entity's id in its scene file ("" for what the game created
  // while running, which save games do not track). respawns: it comes back on GameProgress::respawn (a bonfire rest)
  // after being destroyed, its state forgotten; without it a destroyed entity stays gone in that slot.
  std::string saveId() const;
  bool respawns() const;
  void setRespawns(bool respawns);
  // A value kept for this entity in the save slot in use (a door opened, a lever pulled, a chest emptied), there the
  // next time its scene loads. Numbers, strings, booleans, arrays and objects; null forgets the key. False (with a
  // warning) for an entity save games do not track, or with no slot in use.
  bool setSavedState(const std::string &key, const nlohmann::json &value);
  // null when there is none
  nlohmann::json savedState(const std::string &key) const;

  // The Transform and Light components, or null (the pointer stays good until the entity loses the component)
  Transform *transform() const;
  Light *light() const;
  // Its ParticleEmitter, or null: every plain field reads and writes (active, emitRate, startColor, ...). The pointer
  // stays good until the entity loses the component.
  ParticleEmitter *particles() const;
  // Adds a ParticleEmitter with the defaults (the one it has already, unchanged) and returns it; null for an entity
  // that is gone. removeParticles takes it off, particles and all.
  ParticleEmitter *addParticles();
  void removeParticles();
  // Emits `count` particles at once, from where the entity is, whether the emitter is active or not (an emitter with
  // active = false only bursts: explosions, sparks). Stops at its maxParticles; does nothing without an emitter.
  void burst(int count);
  // Removes every live particle (an emitter that is active goes on emitting)
  void clearParticles();
  // Its Trail (components/trail.h: a ribbon behind an edge that moves), or null; as particles()
  Trail *trail() const;
  // Adds a Trail (the one it has already, unchanged) and returns it; null for an entity that is gone. With a Hitbox its
  // edge is the hitbox's: the blade.
  Trail *addTrail();
  void removeTrail();
  // Whether it has a Script component
  bool hasScript() const;
  // Whether it has the component: an engine one ("Model", "RigidBody", "CharacterController", "Light", "Camera",
  // "Animator", "AnimationStateMachine", "Script", "Transform", "AudioSource", "Skybox", "Collision",
  // "ParticleEmitter", "Trail", "Hidden", "CameraRig", "Tags", "Joint", "NavAgent", "NavLink", "Hitbox", "Hurtboxes",
  // "Ragdoll", "SpringBones", "Behavior", "Parent") or a game component registered with Engine::registerComponent, by
  // its name
  bool has(std::string_view component) const;

  // Tags (see components/tags.h): labels to find groups of entities by (Engine::findTagged). Each tag is kept once, an
  // empty one is ignored, and the entity's last tag removed takes the Tags component with it.
  void addTag(const std::string &tag);
  void removeTag(const std::string &tag);
  bool hasTag(const std::string &tag) const;
  std::vector<std::string> tags() const;

  // Where it is; rotation is Euler angles in degrees, scale a size factor. A destroyed entity is at the origin.
  glm::vec3 position() const;
  void setPosition(const glm::vec3 &position);
  glm::vec3 rotation() const;
  void setRotation(const glm::vec3 &rotation);
  glm::vec3 scale() const;
  void setScale(const glm::vec3 &scale);
  // Where it faces on the ground, -Z turned by its yaw (rotation.y), and the way to its right: unit vectors
  glm::vec3 forward() const;
  glm::vec3 right() const;

  // Removes the entity and all its components, unregistering its light or camera. Not while iterating the components of
  // that entity's type (forEachComponent): collect the entities first, then destroy them.
  void destroy();

  // Hierarchy (see components/parent.h): an empty or invalid handle as parent frees it
  GameEntity parent() const;
  bool setParent(const GameEntity &parent);
  std::vector<GameEntity> children() const;
  // Bone sockets: makes this entity follow `bone` of `target`'s skeleton (or of the first animated model below it),
  // snapping to the bone (plus `options.offset` and `options.rotation`) unless `options.keepWorld` is true. detach()
  // lets go, keeping its current place in the world; attachedBone() is the bone name ("" when not attached to one).
  bool attachTo(const GameEntity &target, const std::string &bone, const AttachOptions &options = {});
  void detach();
  std::string attachedBone() const;
  std::vector<std::string> bones() const;

  // Looks: a color for the whole model (no model: nothing), emission, and whether it is drawn at all. color() is the
  // first part's color (white without a model).
  // A `submesh` (counted from 0, as the editor lists them) or a `part` (an OBJ object/group or glTF node, by name)
  // limits a look to that part of the model; -1, the default, is every part.
  glm::vec3 color() const;
  void setColor(const glm::vec3 &color, int submesh = -1);
  void setColor(const glm::vec3 &color, const std::string &part);
  void setEmission(const glm::vec3 &color, float strength = 1.0f, int submesh = -1);
  void setEmission(const glm::vec3 &color, float strength, const std::string &part);
  void setVisible(bool visible, int submesh = -1);
  void setVisible(bool visible, const std::string &part);
  bool isVisible() const;
  bool isVisible(int submesh) const;
  bool isVisible(const std::string &part) const;
  // slot: "diffuse", "normal", "emission", "metallicRoughness" (G roughness, B metallic), "occlusion" (R) or "height"
  // (R: white high); path relative to assets/ like every asset path
  void setTexture(const std::string &slot, const std::string &path, int submesh = -1);
  void setTexture(const std::string &slot, const std::string &path, const std::string &part);
  void setTexture(TextureSlot slot, const std::string &path, int submesh = -1);
  void setTexture(TextureSlot slot, const std::string &path, const std::string &part);
  // PBR material values, 0 to 1 (they multiply the metallicRoughness texture, when there is one)
  void setMetallic(float metallic, int submesh = -1);
  void setMetallic(float metallic, const std::string &part);
  void setRoughness(float roughness, int submesh = -1);
  void setRoughness(float roughness, const std::string &part);
  // Unlit parts are shown at their color alone: no lights, shadows or reflections (the black hole's void)
  void setUnlit(bool unlit, int submesh = -1);
  void setUnlit(bool unlit, const std::string &part);
  void setScreenReflections(bool enabled, int submesh = -1);
  void setScreenReflections(bool enabled, const std::string &part);
  void setRefraction(float refraction, int submesh = -1);
  void setRefraction(float refraction, const std::string &part);
  // How deep the height map makes the surface look, in texture coordinates (0 to 0.2, default 0.02; 0 turns it off)
  void setHeightScale(float scale, int submesh = -1);
  void setHeightScale(float scale, const std::string &part);

  // Sets its Collision box (adding one if needed) to its model's bounds, as rotated and scaled now; `fit` scales the
  // box around its center below 1 for forgiving hitboxes, above 1 for generous
  // ones. Call it again after changing the rotation or scale a lot; the box itself does not rotate.
  void fitCollision(float fit = 1.0f, bool isStatic = false);
  // Whether its Collision box overlaps the other's now
  bool isTouching(const GameEntity &other) const;

  // Weapon hitbox (see components/hitbox.h): a capsule along the entity (fitted to its Model when endpoints are left
  // out) that sweeps through the physics world while `active` is true, hitting each target at most once per swing.
  void setHitbox(const HitboxOptions &options = {});
  void removeHitbox();
  bool hasHitbox() const;
  void fitHitbox();
  std::vector<SweepHit> sweep(bool active = true);
  void resetHitbox();

  // Material files (assets/materials/*.mat.json, see systems/render/materialFile.h): a shader with its values, the
  // color, the textures and the PBR values, shared by every part that uses the file. setMaterial gives the part (every
  // part without one) the file's shared material; changing that part afterwards (setColor, setShader...) gives this
  // entity a copy of it, leaving the others as they are. "" gives back the model file's own material. A file that
  // cannot be read is a warning and changes nothing; returns whether the material was set.
  bool setMaterial(const std::string &path, int submesh = -1);
  bool setMaterial(const std::string &path, const std::string &part);
  // The material file a part uses, or was copied from ("" for the model file's own material)
  std::string material(int submesh = 0) const;
  std::string material(const std::string &part) const;

  // Custom surface shaders (see rendering/resources/customShader.h and docs/materials.md): a GLSL file in assets/ with
  // a surface() and/or vertex() function that the engine adds to its lit shader, so lights, shadows and fog still
  // apply. `submesh` is the model's part, counting from 0 as the editor lists them; -1 means every part; a `part` is an
  // OBJ object/group or glTF node, by name, as for setColor. Only this entity's parts change, not others made from the
  // same model file. setShader("") returns to the standard shader. A file that does not compile is logged with its name
  // and the part draws with the standard shader.
  void setShader(const std::string &path, int submesh = -1);
  void setShader(const std::string &path, const std::string &part);
  // The part's shader file, "" for the standard shader (or without a model)
  std::string shader(int submesh = 0) const;
  std::string shader(const std::string &part) const;
  // A value for one of the shader's parameters: a number, vec2/vec3/vec4, or a texture's path (relative to assets/).
  // Needs the part to have a custom shader; a name it does not declare or a value of another kind is a warning.
  void setShaderParam(const std::string &name, const ShaderValue &value, int submesh = -1);
  void setShaderParam(const std::string &name, const ShaderValue &value, const std::string &part);
  // The part's value for a parameter (the file's default until set); nothing for a name the shader does not have
  std::optional<ShaderValue> shaderParam(const std::string &name, int submesh = 0) const;
  std::optional<ShaderValue> shaderParam(const std::string &name, const std::string &part) const;

  // Cubemap (Cubemap component): bakeCubemap captures it and writes its file (Engine::bakeCubemaps does all of them);
  // refreshCubemap captures it again into memory only (what a game does when something in the room changed), until the
  // scene is loaded again. Both are false if it is not a probe or the capture failed. isCubemapStale: its data is of
  // another position, box or resolution than it has now.
  bool bakeCubemap();
  bool refreshCubemap();
  bool isCubemapStale() const;

  // Physics body (RigidBody): its velocity, and a push now (impulse) or this frame (force)
  glm::vec3 velocity() const;
  void setVelocity(const glm::vec3 &velocity);
  void impulse(const glm::vec3 &impulse);
  void force(const glm::vec3 &force);
  // Spin, in degrees per second like every rotation here; torque (N * m, this frame) and angularImpulse (N * m * s,
  // now), in physical units
  glm::vec3 angularVelocity() const;
  void setAngularVelocity(const glm::vec3 &degreesPerSecond);
  void torque(const glm::vec3 &torque);
  void angularImpulse(const glm::vec3 &impulse);
  // A push at a world point instead of the center: it moves the body and spins it (impulse now, force this frame)
  void impulseAt(const glm::vec3 &impulse, const glm::vec3 &worldPoint);
  void forceAt(const glm::vec3 &force, const glm::vec3 &worldPoint);

  // ReverbZone (components/reverbZone.h): sound effects echo while the listener is near; setReverbZone adds or
  // replaces it
  void setReverbZone(const ReverbZone &zone);
  void removeReverbZone();

  // Joint (see components/joint.h): joins its body to another entity's or the world. setJoint adds the component or
  // replaces it, removeJoint takes it off. jointAngle (hinge, degrees) and jointPosition (slider, units) are measured
  // from the pose it was built in, 0 without a built joint of that type. The motor calls switch the component's motor
  // (and so show in the editor): setJointMotorSpeed keeps a speed up (deg/s, units/s), setJointMotorTarget goes to a
  // pose (degrees, units) and holds it, stopJointMotor lets it move freely. They warn when there is no joint.
  // isJointBroken: it came apart past its breakForce or breakTorque (the script heard onJointBroken). setJoint builds
  // it again, even with the same values: to steer a motor every frame use setJointMotorSpeed/Target, which leave a
  // broken joint broken.
  void setJoint(const Joint &joint);
  void removeJoint();
  bool hasJoint() const;
  bool isJointBroken() const;
  float jointAngle() const;
  float jointPosition() const;
  void setJointMotorSpeed(float speed);
  void setJointMotorTarget(float target);
  void stopJointMotor();

  // Navigation agent (see NavAgent and NavigationSystem): moveTo sends it to the walkable ground nearest to the point
  // (within a unit), and it walks there around walls and other agents; false, and it stays as it was, when it has no
  // NavAgent (a warning), there is no navigation map (nav.build) or no ground near the point. stopMoving stops it.
  // agentState is "idle" (nowhere to go), "moving", "arrived" (within its stoppingDistance of the target) or
  // "unreachable" (no way there: it goes to the nearest point it can reach). agentVelocity is its velocity on the
  // ground. setAgentSpeed changes the NavAgent's maxSpeed.
  bool moveTo(const glm::vec3 &point);
  void stopMoving();
  std::string agentState() const;
  glm::vec3 agentVelocity() const;
  void setAgentSpeed(float speed);
  // NavLink (components/navLink.h): agents jump, climb or walk from this entity to `to` where the ground does not lead.
  // setNavLink adds or replaces it. On an agent, navLink is the link's entity while it crosses one (none: valid() is
  // false), and finishNavLink ends the crossing where the agent is: a script does when it is over a `manual` link.
  // On a character that climbs one, navLink is its ladder and finishNavLink lets go of it.
  void setNavLink(const NavLink &link);
  void removeNavLink();
  GameEntity navLink() const;
  bool finishNavLink();
  // For a character that is no NavAgent, the player's: gets on the ladder (an entity with a Climb NavLink) at the
  // nearest place of it, at most `reach` from its feet: at its foot, from the top or in the middle of a fall. Then
  // setClimbSpeed takes it up, or down when negative, in units per second (it stays set; 0 as it gets on), and it
  // comes off by itself at either end. Meanwhile `move` does nothing, gravity does not pull it and it faces the ladder;
  // jump leaps off, finishNavLink lets go, and Engine::onNavLink tells of the start and the end. False when it cannot
  // now: too far, limp, in a pair, on a link, the ladder is off, or somebody is on that part of it.
  bool climb(const GameEntity &ladder, float reach = 1.5f);
  void setClimbSpeed(float speed);
  // Where it is on the ladder, for its animation: `height` of `length` along it, the speed it goes at (0 when somebody
  // is in the way), and `over`, while it gets on or goes over the edge at the top, by itself. Nothing when on none.
  // An agent on its way over a Climb link has it too.
  std::optional<LadderPlace> climbing() const;

  // Behavior tree (docs/ai.md): the file that decides what it does ("ai/guard.behavior.json"; "" takes it off).
  // Another file, or enableBehavior(false), ends what it was doing, telling its actions; enabled again, it begins from
  // the root. Its memory stays through both.
  void setBehavior(const std::string &path);
  std::string behavior() const;
  void enableBehavior(bool enabled);
  bool behaviorEnabled() const;
  // What its tree reads as "$name" and its `check` and `set` nodes use: a boolean, a number, a text, a place or an
  // entity (BehaviorEntity); nothing (std::monostate) forgets it, and is what an entity that is gone reads as. False,
  // with a warning, without a Behavior.
  BehaviorValue memory(const std::string &name) const;
  bool setMemory(const std::string &name, const BehaviorValue &value);

  // Sight: whether the target is within `range` and inside the field of view around where this entity faces (its
  // yaw), and nothing blocks the line from its eye to the target's position: a physics raycast that ignores both
  // entities' own bodies and sensors, so walls, floors and crates block it. The check is kept for a moment for the
  // editor's "Show agents" view.
  bool canSee(const GameEntity &target, const SightOptions &options = {}) const;
  // The straight distance between the two positions; a destroyed entity is at the origin
  float distanceTo(const GameEntity &other) const;

  // The collision layer (see CollisionLayers) of its RigidBody, CharacterController and Collision, whichever it has:
  // what it hits and what hits it. "default" for an entity with none of them. setLayer takes effect at once, also on a
  // body that is already simulating; a name that is no layer is a warning and changes nothing.
  std::string layer() const;
  void setLayer(const std::string &layer);

  // Character (CharacterController): walk at this velocity until told otherwise, jump at this speed
  void move(const glm::vec3 &velocity);
  void jump(float speed);
  bool onGround() const;

  // Animation clip of its model, blended in over `fadeSeconds`; the clips there are
  // With `rootMotion` the clip's root bone moves the character, not the mesh (see docs/animation.md, "Root motion")
  void play(const std::string &clip, float fadeSeconds = kDefaultFade, bool loop = true,
            const RootMotion &rootMotion = RootMotion());
  std::vector<std::string> clips() const;
  // Gives its model the clips of another glTF file, of the same rig or of another humanoid
  // (rendering/resources/clipSharing.h): all the entities of that model have them from then on. The options name the
  // clip of a file with one, and say which bone is which where the names do not. The file is read here, so call it
  // while loading; a model's `<model>.import.json` ("animations": [files]) does the same whenever the model is loaded,
  // in the background. False when the model is not animated, or the file has no clip for it.
  bool addClips(const std::string &file, const ClipSharing::Options &options = {});
  // Animation state machine: its definition file (relative to assets/; see docs/animation.md), parameters, triggers and
  // state. setAnimator("") removes it. A manual play() takes the Animator over until the machine's next state change.
  void setAnimator(const std::string &path);
  void setParam(const std::string &name, float value);
  void setParam(const std::string &name, bool value);
  // Any other number (an int, a double) is a float parameter; the exact bool and float overloads above win over this
  template <typename T, typename = std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>>>
  void setParam(const std::string &name, T value) {
    setParam(name, static_cast<float>(value));
  }
  float param(const std::string &name) const;
  void trigger(const std::string &name);
  // The state it is in, "" without a machine
  std::string animationState() const;
  // The state of one of the machine's layers; "" without a machine or for a layer it does not have ("base" is the same
  // as animationState())
  std::string animationLayerState(const std::string &layer) const;
  // Whether a window of its animation state machine's events with that name is open, in any layer: true from the
  // window's begin event until its end (see Engine::onAnimationEvent). False without a machine.
  bool inAnimationWindow(const std::string &name) const;
  // Whether root motion moves it (it is animated by a state or play with root motion, or is the character that one
  // moves); while it does, its `move` is the animation's. rootMotionDelta is what it moved it by in the last physics
  // step, in world space.
  bool rootMotionActive() const;
  glm::vec3 rootMotionDelta() const;
  // Its skeleton (this entity's model, or the first one below it) turns toward a world point or toward another entity
  // after the animation: the chest and head by default, or the bones named in `options.bones`; see LookAtOptions and
  // docs/characters.md, "Look-at". stopLookAt eases it out.
  void lookAt(const glm::vec3 &target, const LookAtOptions &options = LookAtOptions());
  void lookAt(const GameEntity &target, const LookAtOptions &options = LookAtOptions());
  void stopLookAt();
  bool isLookingAt() const;
  // Two characters in one animation (docs/animation.md, "Paired animations"): a backstab, a riposte, a grab. Both begin
  // their side of it, this one goes to its place beside `target` (or the target to its own, with `bringTarget`) over
  // `options.blend` seconds, and they stay so until either's state or clip is over: nothing else moves or turns them
  // meanwhile, and they do not push each other. False when they cannot now: one is gone, limp, on a NavLink or in
  // another pair; or, with a warning, when a state or a clip is not there. How near they must be, and who may do it to
  // whom, is the game's to check first. Engine::onPairEnded tells when it is over; stopPair lets both go sooner, with
  // what they play going on. pairedWith is the other one (none: valid() is false).
  bool pair(const GameEntity &target, const PairOptions &options = PairOptions());
  void stopPair();
  GameEntity pairedWith() const;
  // Makes the character go limp and fall by physics (on), with a push `options.impulse` at `options.at`; or gets it up
  // again (off), blending from the ragdoll's pose to the animation over `options.blendBack` seconds with the character
  // standing where the hips ended (see docs/characters.md, "Ragdoll"). False when there is no skinned model
  // to do it to.
  bool ragdoll(bool on, const RagdollOptions &options = RagdollOptions());
  bool isRagdoll() const;
  // Moves it somewhere else in the world (a bonfire warp, a door to another area, a respawn): its position (and
  // rotation, if given) and no velocity left. While a world streams, the game then holds until the areas around the
  // destination are loaded (the areas within their load distance of it, whatever the streaming focus is): the game
  // clock stops (scripts run with a delta of 0, nothing falls), the loading screen shows when that takes longer than
  // its delay, and Engine::onTeleported is called when it is over. Without streaming (or with waitForAreas off, or in
  // the editor's frozen game) the move is all, and onTeleported is called in the same frame. A teleport while one waits
  // replaces it (the replaced one's onTeleported is called then; the same entity sent again hears only the last). A
  // scene switch or the editor's Stop drops a waiting teleport without a call. `position` is as Transform::position: in
  // the parent's space for a child (warned), so teleport the root. False if the entity does not exist. Lua:
  // entity:teleport(position, {rotation, wait}); the entity's script gets onTeleported(self) and the game script
  // onTeleported(entity).
  bool teleport(const glm::vec3 &position, const TeleportOptions &options = TeleportOptions());
  // The character's ragdoll settings (components/ragdoll.h): adds or updates the component, or removes it. Without
  // it a character still goes limp, with the defaults.
  void setRagdollSettings(const RagdollSettings &settings);
  void removeRagdollSettings();
  // Weapons hit a capsule on each bone of its animated model, fitted to the mesh and posed by the animation, instead of
  // its character capsule or body, and SweepHit::bone says which (components/hurtboxes.h; docs/characters.md,
  // "Hurtboxes"). Adds or replaces the component; removeHurtboxes takes it off, and the capsule is hit again.
  void setHurtboxes(const Hurtboxes &settings = Hurtboxes());
  void removeHurtboxes();
  // One bone's hurtbox off (weapons pass through it) or on again. False without hurtboxes or without that bone.
  bool setHurtboxEnabled(const std::string &bone, bool enabled);
  bool isHurtboxEnabled(const std::string &bone) const; // false also without hurtboxes or without that bone
  // The bones that have a hurtbox, off ones too, whether or not the component is there; empty without a skinned model
  std::vector<std::string> hurtboxBones() const;
  // Spring bones (components/springBones.h): secondary motion for capes, hair, ropes, tails and banners
  void setSpringBones(const SpringBones &springs);
  void removeSpringBones();
  void resetSpringBones();
  // Its AudioSource (see components/audioSource.h): the sound attached to it, heard from where the entity is as it
  // moves. All of these do nothing without one (add it in the editor, or with the builder's withSound). playAudio
  // starts it over (or continues it after pauseAudio), stopAudio stops and rewinds it. Volume is 1 for normal,
  // pitch 1 for the sound as recorded.
  void playAudio();
  void stopAudio();
  void pauseAudio();
  // Playing and not paused: false once a sound that does not loop has ended
  bool isAudioPlaying() const;
  float audioVolume() const;
  void setAudioVolume(float volume);
  float audioPitch() const;
  void setAudioPitch(float pitch);
  bool audioLoop() const;
  void setAudioLoop(bool loop);
  bool audioOcclusion() const;
  void setAudioOcclusion(bool occlusion);
  // A sound from where it is; returns a handle for GameSound::stop and friends (0: nothing played)
  uint32_t sound(const std::string &path, float volume = 1.0f, float pitch = 1.0f);

private:
  template <typename T> T &system() const; // in engine.h
  bool hasModel() const;
  int partNamed(const std::string &part) const; // the submesh, -1 (with a warning) when there is none
  Entity animatedModel() const;                 // itself or the first one below it with a skeleton, -1 for none

  Engine *m_engine = nullptr;
  Entity m_id = -1;
};

// One target struck by GameEntity::sweep during a weapon's swing
struct SweepHit {
  GameEntity entity;
  float distance = 0.0f;
  glm::vec3 point{0.0f};
  glm::vec3 normal{0.0f, 1.0f, 0.0f};
  std::string bone; // the hurtbox hit, for an entity with hurtboxes; else empty
};

// A bone socket for EntityDesc: follows `bone` of `target`'s skeleton (see GameEntity::attachTo); the description's
// position, rotation and scale are then relative to the bone
struct SocketDesc {
  Entity target = -1;
  std::string bone;
};

// What Engine::create builds an entity from; every field is optional.
struct EntityDesc {
  // "box", "sphere" or "cylinder" (the engine's own models), or a model file; empty: no model, only a Transform
  std::string model;
  glm::vec3 position{0.0f};
  glm::vec3 rotation{0.0f}; // degrees
  glm::vec3 scale{1.0f};
  std::optional<glm::vec3> color;    // a solid color for the whole model
  std::optional<glm::vec3> emission; // glows in this color, `glow` strong
  float glow = 1.5f;
  std::optional<BodyType> body; // a physics body, shaped by `shape` (see RigidBody) and `mass` (dynamic only)
  BodyShape shape = BodyShape::Box;
  float mass = 0.0f;
  bool collision = false;                 // a Collision box that hugs the model (see GameEntity::fitCollision)
  std::optional<HitboxOptions> hitbox;    // a swept weapon capsule (see GameEntity::setHitbox)
  std::optional<RagdollSettings> ragdoll; // ragdoll settings (see GameEntity::setRagdollSettings)
  std::optional<Hurtboxes> hurtboxes;     // a capsule per bone for weapons to hit (see GameEntity::setHurtboxes)
  std::optional<SpringBones> springBones; // spring bone chains and colliders (see GameEntity::setSpringBones)
  std::optional<SocketDesc> socket;       // follows a bone; position, rotation and scale are relative to it
  // A walking character (see CharacterController): radius, height, maxSlope and stepHeight; the Transform is the
  // capsule's middle. A character is its own physics body, so it replaces `body` when both are given.
  std::optional<CharacterController> character;
  // A walker over the navigation map (see NavAgent): with a `character` it moves the character, else the Transform
  std::optional<NavAgent> agent;
  // Game components registered with Engine::registerComponent, by their name, added with the values their default
  // constructor gives ("Player"); one nothing registered is skipped with a warning
  std::vector<std::string> components;
  // The collision layer of its body, character and collision box (see CollisionLayers); empty: "default"
  std::string layer;
  std::string script;            // a Lua script, relative to assets/ ("scripts/coin.lua")
  std::string behavior;          // a behavior tree, relative to assets/ (see GameEntity::setBehavior)
  std::vector<std::string> tags; // see GameEntity::addTag
};
