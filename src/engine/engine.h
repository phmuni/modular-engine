#pragma once
// Main engine class: initialization, game loop, and entity creation interface.

#include "components/animator.h"
#include "components/audioSource.h"
#include "components/characterController.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/hitbox.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightmap.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/parent.h"
#include "components/ragdoll.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/springBones.h"
#include "components/ssrSettings.h"
#include "components/transform.h"
#include "engine/app.h"
#include "engine/gameCamera.h"
#include "engine/gameEntity.h"
#include "engine/gameTime.h"
#include "engine/gameTween.h"
#include "engine/gameUI.h"
#include "engine/streamingSystem.h"
#include "foundation/collisionLayers.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/componentRegistry.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "foundation/profiler.h"
#include "rendering/dynamicResolution.h"
#include "rendering/gpuFrameTimer.h"
#include "rendering/graphicsSettings.h"
#include "rendering/lightProbes.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/ssao.h"
#include "rendering/volumetricFog.h"
#include "systems/animation/animationEvent.h"
#include "systems/animation/inverseKinematics.h"
#include "systems/app/stateSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollOptions.h"
#include "systems/render/decals.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/prefabFileEdit.h"
#include <SDL3/SDL_events.h>
#include <chrono>
#include <deque>
#include <exception>
#include <functional>
#include <glm/glm.hpp>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Rml {
class Context;
class ElementDocument;
} // namespace Rml
class SaveData;
class GameProgress;
class PlayerSettings;
class PauseMenu;
class MenuSystem;
class LoadingScreen;
class SceneSerializer;
class InputSystem;
struct Camera;
class ScriptSystem;
struct SceneRead;

class Renderer;
class McpService;

class Engine {
public:
  class EntityBuilder {
  public:
    EntityBuilder(Engine &engine, std::string_view name);

    // Rotation in degrees (applied Y, then X, then Z); unrotated and at full size by default
    EntityBuilder &withModel(std::string_view modelPath, glm::vec3 position, glm::vec3 rotation = glm::vec3(0.0f),
                             glm::vec3 scale = glm::vec3(1.0f), uint32_t shaderHandle = 0);
    EntityBuilder &withCollision(const glm::vec3 &scale, bool isStatic = false);
    // A Collision box that hugs the model as placed (see Engine::fitCollisionToModel); needs withModel
    EntityBuilder &withModelCollision(float fit = 1.0f, bool isStatic = false);

    template <typename T, typename... Args> EntityBuilder &withComponent(Args &&...args) {
      auto values = std::make_tuple(std::forward<Args>(args)...);
      m_actions.emplace_back([&engine = m_engine, values = std::move(values)](Entity entity) mutable {
        std::apply(
            [&](auto &&...unpacked) { engine.addComponent<T>(entity, std::forward<decltype(unpacked)>(unpacked)...); },
            values);
      });
      return *this;
    }

    EntityBuilder &withTransform(glm::vec3 position, glm::vec3 rotation = glm::vec3(0.0f),
                                 glm::vec3 scale = glm::vec3(1.0f)) {
      return withComponent<Transform>(position, rotation, scale);
    }

    EntityBuilder &withEmission(const glm::vec3 &color, float strength);
    EntityBuilder &withSolidColor(const glm::vec3 &color);
    // Shown at its color alone: no lights, shadows or reflections (KHR_materials_unlit)
    EntityBuilder &withUnlit(bool unlit = true);
    // A light, registered with the light system: Light::directional(...), Light::point(...) or Light::spot(...).
    // The light is placed and aimed by the entity: Light::position and Light::direction are local to its Transform
    // (add withTransform), so a light on a child entity turns with its parent. Light::withRange(...) sets how far a
    // point or spot light reaches.
    EntityBuilder &withLight(const Light &light);
    // Plays from the entity's position; see AudioSource for the other settings
    EntityBuilder &withSound(std::string_view path, bool loop = true, float volume = 1.0f) {
      return withComponent<AudioSource>(std::string(path), volume, 1.0f, loop);
    }
    // A physics body (see RigidBody): its shape fits the model unless a size is given
    EntityBuilder &withRigidBody(BodyType type, BodyShape shape = BodyShape::Box, float mass = 0.0f) {
      RigidBody body;
      body.type = type;
      body.shape = shape;
      body.mass = mass;
      return withComponent<RigidBody>(body);
    }
    // A Lua script for its behavior (see Script), e.g. withScript("scripts/coin.lua")
    EntityBuilder &withScript(std::string_view path) { return withComponent<Script>(std::string(path)); }
    // Plays a clip of its animated model (see Animator); empty: the first
    EntityBuilder &withAnimation(std::string_view clip = {}, bool loop = true) {
      Animator animator;
      animator.clip = std::string(clip);
      animator.loop = loop;
      return withComponent<Animator>(animator);
    }
    // A walking character (see CharacterController), the Transform at the capsule's middle
    EntityBuilder &withCharacter(float radius = 0.35f, float height = 1.8f) {
      CharacterController controller;
      controller.radius = radius;
      controller.height = height;
      return withComponent<CharacterController>(controller);
    }
    // Follows `parent` (see components/parent.h); the position, rotation and scale given to withModel or
    // withTransform are then relative to the parent
    EntityBuilder &withParent(Entity parent) {
      m_parent = parent;
      m_bone.clear();
      return *this;
    }
    // Follows `bone` of `parent`'s skeleton (or of the first animated model below `parent`); the position, rotation
    // and scale given to withModel or withTransform are relative to the bone
    EntityBuilder &withSocket(Entity parent, std::string_view bone) {
      m_parent = parent;
      m_bone = std::string(bone);
      return *this;
    }
    // A panorama behind the scene (see Skybox); the first one in the scene is drawn
    EntityBuilder &withSkybox(std::string_view path, float intensity = 1.0f, float rotationDegrees = 0.0f) {
      return withComponent<Skybox>(std::string(path), intensity, rotationDegrees);
    }
    Entity build();

  private:
    struct ModelConfig {
      std::string path;
      glm::vec3 position;
      glm::vec3 rotation;
      glm::vec3 scale;
      uint32_t shaderHandle = 0;
    };

    Engine &m_engine;
    std::string m_name;
    std::optional<ModelConfig> m_model;
    std::vector<std::function<void(Entity)>> m_actions;
    std::optional<Entity> m_entity;
    Entity m_parent = -1;
    std::string m_bone;
  };

  class EntityFactory {
  public:
    explicit EntityFactory(Engine &engine);
    EntityBuilder create(std::string_view name);

  private:
    Engine &m_engine;
  };

  Engine();
  ~Engine();

  void shutdown();

  bool initialize();
  void run(App &app);

  SystemManager &getSystemManager();
  ComponentManager &getComponentManager();
  EntityManager &getEntityManager();

  Entity createEntity();
  EntityFactory entities();
  // Removes an entity and all its components, unregistering its light or camera. Not while iterating the
  // components of that entity's type (forEachComponent): collect the entities first, then destroy them.
  void destroyEntity(Entity entity);
  // Hierarchy (see components/parent.h). setParent keeps the child where it is in the world (parent -1: follows
  // nothing any more) and returns false for a loop; attachToBone makes `child` follow a skeleton bone of `target` (or
  // of the first animated model below it), snapping to the bone unless `options.keepWorld` is true; setLocalTransform
  // places a child relative to its parent or bone (an entity without one: in the world).
  bool setParent(Entity child, Entity parent);
  bool attachToBone(Entity child, Entity target, std::string_view bone, const AttachOptions &options = {});
  std::string getAttachedBone(Entity entity);
  Entity getParent(Entity entity);
  std::vector<Entity> getChildren(Entity entity);
  void setLocalTransform(Entity entity, const Transform &local);

  // The first entity with this Name (as the scene file and the editor show it), or -1. A linear search: look entities
  // up once (in setup or onSceneLoaded) and keep the handles.
  Entity findEntity(std::string_view name);
  // Whether the entity exists: handles of destroyed entities (or of a scene that loadScene replaced) do not
  bool isAlive(Entity entity) const;
  // Whether the game created the entity while it ran (a script's engine.create or spawn, an App's create): it is not
  // part of the scene, so the editor's Save Scene leaves it out and Stop discards it (the game then starts over).
  // What the editor makes (add, duplicate, paste, drop) and what loadScene reads are the scene's; the parts of a
  // runtime prefab are runtime too. Undo and redo keep it. Not in the scene or prefab files.
  bool isRuntime(Entity entity) const;

  // The game API: what Lua scripts do, for C++ games too. The Lua bindings only convert types and call these, so
  // the two languages stay the same (tools/check_api_parity.py fails the build when one gets ahead).
  // A GameEntity is a cheap handle with the entity's own methods (position, move, destroy, setColor...).
  GameEntity entity(Entity entity);
  // The first entity named so, or an empty handle (valid() is false); all of them, by entity number
  GameEntity find(std::string_view name);
  std::vector<GameEntity> findAll(std::string_view name);
  // Every entity with the tag (see GameEntity::addTag), by entity number. Looks only at tagged entities, so it
  // stays cheap in a big scene; still, find them once and keep the handles rather than asking every frame.
  std::vector<GameEntity> findTagged(std::string_view tag);
  // Every entity with the component, named as GameEntity::has takes it ("Model", or a registered game component)
  std::vector<GameEntity> findWithComponent(std::string_view component);
  bool hasComponent(Entity entity, std::string_view component);
  // An entity from a description: a model (or the engine's box, sphere, cylinder), color, physics body, script...
  GameEntity create(std::string_view name, const EntityDesc &desc = {});
  // A copy of a prefab file (see instantiate), as a handle; empty if the file cannot be read
  GameEntity spawn(std::string_view prefabPath, glm::vec3 position = glm::vec3(0.0f),
                   glm::vec3 rotation = glm::vec3(0.0f));
  // Changing a game's UI, the active camera and time (the Lua ui, camera and time tables)
  GameUI &ui() { return m_ui; }
  GameCamera &camera() { return m_camera; }
  GameTime &time() { return m_time; }
  // Animating entities and numbers over time (the Lua tween table), on game time like timers
  GameTween &tween() { return m_tween; }

  // The color the image is cleared to, behind the skybox panorama (black until set). It lives in the scene, on the
  // first Skybox component (setSkyColor adds an entity named "Sky" with one when there is none), so scene files keep
  // it and the editor shows it.
  void setSkyColor(const glm::vec3 &color);
  glm::vec3 skyColor();
  // Fog and ambient light of the scene, kept in the same Skybox component as the sky color (so a scene file keeps
  // them, and the editor's Skybox panel edits them). setFog replaces all of the fog's settings; to change one,
  // start from fog(). With `matchSky` the fog takes the sky color, so distant things fade into the sky.
  void setFog(const Fog &fog);
  Fog fog();
  // Fog that the lights show in, shadows and all (see VolumetricFog in components/skybox.h), kept in the same Skybox.
  // Whether it is drawn, and how finely, is the player's: Medium by default.
  void setVolumetricFog(const VolumetricFog &fog);
  VolumetricFog volumetricFog();
  void setVolumetricFogQuality(VolumetricFogQuality quality);
  VolumetricFogQuality volumetricFogQuality();
  // Light added to everything lit, from nowhere: color times intensity (0 adds nothing). Lights have no ambient of
  // their own; this and the sky's image-based lighting (setEnvironmentIntensity) are the fill.
  void setAmbient(const glm::vec3 &color, float intensity);
  glm::vec3 ambientColor();
  float ambientIntensity();
  // How strongly the sky lights the scene (the Skybox's image-based lighting: diffuse light and reflections from the
  // panorama, or evenly from the sky color without one); 1 by default, 0 turns it off
  void setEnvironmentIntensity(float intensity);
  float environmentIntensity();

  // Cubemaps (the Cubemap component, see components/cubemap.h and rendering/cubemaps.h):
  // static captures of a place that light the things inside their box, taken when the scene loads or read from a baked
  // file. Nothing happens per frame; these are the ways to take them again.
  // Captures every probe of the open scenes and writes each one's file (assets/probes/<scene file name>/<entity
  // name>.probe, or the probe's own bakedPath when it is an absolute path), setting its bakedPath: the scene changes,
  // so saving it keeps the path. Returns how many were baked. Writes nothing (0) while the editor is testing (Play).
  int bakeCubemaps();
  // The same for one entity; false if it is not a probe, the capture failed or the file could not be written
  bool bakeCubemap(Entity entity);
  // Captures one probe again into memory only (no file is written, bakedPath stays): what a game does when something
  // in the room changed. The result lasts until the scene is loaded again. False if the entity is not a probe.
  bool refreshCubemap(Entity entity);
  // Whether the probe's data (file or capture) is of another position, box or resolution than it has now
  bool isCubemapStale(Entity entity);
  // Probes in use now (those with data, not hidden), and how many captures were made since the start
  int cubemapCount();
  int cubemapCaptures();

  // Component access. get throws, with a message saying whether the entity lacks the component or no longer
  // exists; tryGet returns null instead.
  template <typename T> T &get(Entity entity) {
    if (T *component = m_componentManager.tryGet<T>(entity))
      return *component;
    throwMissingComponent(entity, typeid(T));
  }

  template <typename T> T *tryGet(Entity entity) { return m_componentManager.tryGet<T>(entity); }

  template <typename T> bool has(Entity entity) { return m_componentManager.has<T>(entity); }

  template <typename T> void removeComponent(Entity entity) { m_componentManager.removeComponent<T>(entity); }

  // allow entity builder to add components without exposing this publicly
  friend class EntityBuilder;
  friend class StreamingSystem;

  // Starts the active scene's world (or stops the streaming when it has none), as the scene becomes the active one;
  // syncSceneWorld does it when the active scene changed since the last look (a switch made without the engine's calls)
  void applySceneWorld();
  void syncSceneWorld();
  int m_worldScene = -1;        // the active scene applySceneWorld last looked at
  std::string m_worldFocusName; // the active scene's worldFocus, looked for again while missing
  unsigned m_worldFocusFrames = 0;
  bool m_worldFromScene =
      false; // the world streaming now is the active scene's (not one a script or the editor started)

  // Collisions between entities with Collision components, using the positions as they are when called (so move,
  // then ask). forEachCollision<A, B> visits each overlapping pair where one entity has A and the other has B, as
  // fn(Entity, A &, Entity, B &); a pair whose entity was destroyed by an earlier call is skipped.
  template <typename A, typename B, typename Fn> void forEachCollision(Fn &&fn) {
    const std::vector<CollisionEvent> pairs = findCollisions(); // a copy: fn may create or destroy entities
    for (const CollisionEvent &pair : pairs) {
      if (A *a = tryGet<A>(pair.a)) {
        if (B *b = tryGet<B>(pair.b)) {
          fn(pair.a, *a, pair.b, *b);
          continue;
        }
      }
      if (A *a = tryGet<A>(pair.b))
        if (B *b = tryGet<B>(pair.a))
          fn(pair.b, *a, pair.a, *b);
    }
  }
  // Every overlapping pair, each once
  const std::vector<CollisionEvent> &findCollisions();

  // Physics (Jolt): bodies come from RigidBody components and characters from CharacterController ones. physics()
  // gives velocities, impulses, gravity, raycasts against bodies and the contacts of the last update.
  PhysicsSystem &physics();
  // The collision layers and which of them collide: the names bodies, characters and Collision boxes are put on
  // (RigidBody::layer, GameEntity::setLayer), the matrix, and the masks raycasts take. Set them up in `setup`; a Lua
  // project's project.json does it for you. See CollisionLayers.
  CollisionLayers &layers() { return m_layers; }
  // Pathfinding over the walkable ground of the physics world: build() the map once the level exists, then
  // findPath(from, to) for a path around obstacles (see NavigationSystem)
  NavigationSystem &navigation();
  // Lua scripts: entity scripts are Script components; scripts().runGameScript(path) adds one for the whole game
  ScriptSystem &scripts();

  // Skeletal animation (glTF): plays a clip of the entity's model, fading over from the one playing for
  // `fadeSeconds`; adds an Animator if it has none. Playing the clip already playing keeps it going.
  // `rootMotion` makes the clip's root bone move the character instead of the mesh (README, "Root motion").
  void playAnimation(Entity entity, std::string_view clip, float fadeSeconds = 0.2f, bool loop = true,
                     const RootMotion &rootMotion = RootMotion());
  // The clips of the entity's model, in file order (empty for a model without animations), and the names of the bones
  // in its skeleton (or in the first animated model below it)
  std::vector<std::string> getAnimationClips(Entity entity);
  // Gives the entity's model the clips of another glTF file, of the same rig or of another humanoid
  // (rendering/resources/clipSharing.h): all the entities of that model have them from then on. The options name the
  // clip of a file with one, and say which bone is which where the names do not. The file is read here, so call it
  // while loading; a model's `<model>.import.json` ("animations": [files]) does the same whenever the model is loaded,
  // in the background. False when the model is not animated, or the file has no clip for it.
  bool addAnimationClips(Entity entity, const std::string &file, const ClipSharing::Options &options = {});
  // Takes them out again, from every entity of the model (one playing such a clip stops where it cannot find it). False
  // when the file gave it none.
  bool removeAnimationClips(Entity entity, const std::string &file);
  std::vector<std::string> getAnimationBones(Entity entity);

  // Animation state machines (see components/animationStateMachine.h and the README): setAnimator gives the entity the
  // machine in a JSON file (relative to assets/; adds an AnimationStateMachine and an Animator if needed) and starts it
  // in its default state. A file that is missing or invalid is logged and the machine does nothing. An empty path
  // removes the machine and leaves the Animator where it was. playAnimation on an entity with a machine takes the
  // Animator over until the machine's next state change.
  void setAnimator(Entity entity, std::string_view path);
  // A parameter's value: a float, or a bool (true is 1). One the file does not declare is a warning and is ignored.
  void setAnimationParam(Entity entity, std::string_view name, float value);
  void setAnimationParam(Entity entity, std::string_view name, bool value);
  // Raises a trigger parameter: the next transition that waits for it may fire, and uses it up
  void triggerAnimation(Entity entity, std::string_view name);
  // A parameter's value (0 for an unknown one)
  float getAnimationParam(Entity entity, std::string_view name);
  // The state its machine is in ("" without a machine or with a file that does not load). `layer` names one of the
  // machine's layers; "" or "base" is the top-level states, and a name the file does not have gives "".
  std::string getAnimationState(Entity entity, std::string_view layer = std::string_view());
  // Calls `listener` whenever a state machine moves to another state (not for its first, default state): the entity,
  // the names of the state it left and the one it entered, and the layer it happened in ("base" for the top-level
  // states). Lua scripts get onStateChanged(self, old, new, layer).
  void onAnimationStateChanged(
      std::function<void(const GameEntity &, const std::string &, const std::string &, const std::string &)> listener);
  // Calls `listener` for the animation events of every state machine (see the README, "Animation events"): the entity
  // and the event, whose phase is Fire for a moment of a clip, and Begin and End for a window of it (the machine
  // always ends what it began, also when the state is left or the machine goes away). They come after the frame's state
  // changes, in the order they happened for each machine; a listener may change anything, the entities it was told of
  // are checked to be alive before each one. Lua scripts get onAnimationEvent(self, name, phase, layer).
  void onAnimationEvent(std::function<void(const GameEntity &, const AnimationEvent &)> listener);
  // Calls `listener` when an agent starts (true) or ends (false) its way over a NavLink: the agent and the link's
  // entity (which may be gone by the end). Lua scripts get onNavLink(self, link, "start" or "end").
  void onNavLink(std::function<void(const GameEntity &agent, const GameEntity &link, bool started)> listener);
  // Whether a window of that name is open on the entity, in any layer: true from the Begin event until the End one (a
  // listener told of the Begin sees true, one told of the End sees false)
  bool inAnimationWindow(Entity entity, std::string_view name);
  // Whether root motion (a state with "rootMotion", or play with it) moves the entity: it is the one animated, or the
  // character that is moved by it. While it does, what scripts and agents set as the character's `move` is replaced.
  bool rootMotionActive(Entity entity);
  // What root motion moved the entity by in the last physics step, in world space (zero when it is not active)
  glm::vec3 rootMotionDelta(Entity entity);
  // Look-at (README, "Look-at"): the bones of the entity's skeleton (the model itself, or the first one under the
  // entity) turn toward a point or toward another entity's position, after the animation, eased in and out. clearLookAt
  // lets it go. `options.bones` empty: the humanoid's chest and head.
  void lookAt(Entity entity, const glm::vec3 &target, const LookAtOptions &options = LookAtOptions());
  void lookAtEntity(Entity entity, Entity target, const LookAtOptions &options = LookAtOptions());
  void clearLookAt(Entity entity);
  // Whether it is turning toward something now (not while easing out)
  bool isLookingAt(Entity entity);
  // Ragdoll (README, "Ragdoll"): `on` makes the character (the entity with the CharacterController, its model, or a
  // parent of them) go limp and fall by physics, with `options.impulse` as a push; off blends back to the animation
  // over `options.blendBack` seconds, the character standing where the hips ended. False when the entity has no skinned
  // humanoid model. isRagdoll: the bodies are there (not while blending back).
  bool setRagdoll(Entity entity, bool on, const RagdollOptions &options = RagdollOptions());
  bool isRagdoll(Entity entity);
  // The ragdoll settings of an entity (components/ragdoll.h), added or updated, and removed
  void setRagdollSettings(Entity entity, const RagdollSettings &settings);
  void removeRagdollSettings(Entity entity);
  // Spring bones (components/springBones.h, README "Spring bones"): adds or updates the component (adding an Animator
  // if needed so its rest pose is simulated), removes it, or snaps every chain back to the animated pose on the next
  // update.
  void setSpringBones(Entity entity, const SpringBones &springs);
  void removeSpringBones(Entity entity);
  void resetSpringBones(Entity entity);
  // Bodies that started touching during the last update, one of them with component A and the other with B (each
  // pair once, A's first), e.g. forEachContact<Player, Coin>
  template <typename A, typename B, typename Fn> void forEachContact(Fn &&fn) {
    const std::vector<PhysicsContact> contacts = physics().getContacts();
    for (const PhysicsContact &contact : contacts) {
      if (A *a = tryGet<A>(contact.a)) {
        if (B *b = tryGet<B>(contact.b)) {
          fn(contact.a, *a, contact.b, *b);
          continue;
        }
      }
      if (A *a = tryGet<A>(contact.b))
        if (B *b = tryGet<B>(contact.a))
          fn(contact.b, *a, contact.a, *b);
    }
  }
  // Pairs of bodies that stopped touching during the last update, one of them with component A and the other with B
  // (each pair once, A's first), e.g. forEachContactEnd<Player, Coin>. See PhysicsSystem::getContactEnds: nothing is
  // reported for an entity destroyed while touching.
  template <typename A, typename B, typename Fn> void forEachContactEnd(Fn &&fn) {
    const std::vector<PhysicsContactEnd> ends = physics().getContactEnds();
    for (const PhysicsContactEnd &end : ends) {
      if (A *a = tryGet<A>(end.a)) {
        if (B *b = tryGet<B>(end.b)) {
          fn(end.a, *a, end.b, *b);
          continue;
        }
      }
      if (A *a = tryGet<A>(end.b))
        if (B *b = tryGet<B>(end.a))
          fn(end.b, *a, end.a, *b);
    }
  }
  // The nearest Collision box along a ray, within maxDistance, on the layers in `layerMask` (all by default); see
  // CollisionSystem::raycast
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const std::function<bool(Entity)> &accept = nullptr,
                                uint32_t layerMask = CollisionLayers::kAllLayers);
  // The same with options: the layers and entities to ignore (`characters` is for physics queries, and does nothing
  // here)
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const QueryOptions &options);
  // Only entities that have component T, e.g. raycast<Enemy>(muzzle, forward, 100.0f)
  template <typename T>
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance) {
    return raycast(origin, direction, maxDistance, [this](Entity entity) { return has<T>(entity); });
  }
  // Whether `viewer` sees `target` (see GameEntity::canSee, which is how a game asks)
  bool canSee(Entity viewer, Entity target, const SightOptions &options = {});
  // Picking: the ray from the active camera through a point of the game view (the window's coordinates, like mouse
  // positions; in the editor, measured from the corner of its Game panel), and the nearest model it hits, e.g.
  // pickModel(engine.input().getMousePosition())
  struct Ray {
    glm::vec3 origin;
    glm::vec3 direction; // unit length
  };
  std::optional<Ray> screenRay(glm::vec2 windowPosition);
  // The ground (Terrain) at a place: its height in the world, if there is any, and the layer painted the most there (1
  // to 4; 0 where there is none), for footsteps and the like
  std::optional<float> terrainHeight(float x, float z);
  int terrainLayer(float x, float z);
  // New flat ground `size` world units across that can go from height/2 below `position` to height/2 above it
  Entity createTerrain(std::string_view name, const glm::vec3 &position, float size = 256.0f, float height = 80.0f,
                       int samples = 257);
  // The nearest triangle of a visible model or terrain along a ray, with the surface normal there (see ModelQueries);
  // `accept` skips entities it returns false for
  std::optional<RayHit> raycastModels(const glm::vec3 &origin, const glm::vec3 &direction,
                                      float maxDistance = std::numeric_limits<float>::max(),
                                      const std::function<bool(Entity)> &accept = nullptr);
  std::optional<RayHit> pickModel(glm::vec2 windowPosition);

  // Decals (see systems/render/decals.h): pictures stuck on the surfaces around a place, such as bullet holes and
  // blood. Those that stay in the scene are Decal components instead. On an animated model one bends with the bones.
  // Its number, or 0 when there is no surface there. They go when the scene is replaced and on Stop.
  int addDecal(const DecalOptions &options);
  bool removeDecal(int id);
  void clearDecals();
  int decalCount();
  // Past this many (256 by default, 1024 at most) the oldest goes when one is added; 0 turns them off
  void setMaxDecals(int count);
  int maxDecals();

  // Sets the entity's Collision box (adding one if needed) to its model's bounds, as rotated and scaled by its
  // Transform. `fit` scales the box around its center: below 1 for forgiving hitboxes, above 1 for generous ones.
  // Call it again after changing the rotation or scale a lot; the box itself does not rotate.
  void fitCollisionToModel(Entity entity, float fit = 1.0f, bool isStatic = false);
  // Whether these two entities' boxes overlap now
  bool isColliding(Entity a, Entity b);

  // Weapon hitboxes (see components/hitbox.h): a capsule along the entity (fitted to its Model when endpoints are not
  // given) that sweeps through the physics world while `active` is true, hitting each target at most once per swing.
  void setHitbox(Entity entity, const HitboxOptions &options = {});
  void removeHitbox(Entity entity);
  bool hasHitbox(Entity entity);
  void fitHitboxToModel(Entity entity);
  std::vector<RayHit> sweepHitbox(Entity entity, bool active = true);
  void resetHitbox(Entity entity);

  // Entity creation utilities
  Entity createCameraEntity(std::string_view name, glm::vec3 position, float yaw = 0.0f, float pitch = 0.0f,
                            float fov = 90.0f, bool isActive = true);
  // The camera the scene renders from, or null; set it with Camera::lookAt, or its yaw/pitch then Camera::updateFront
  Camera *getActiveCamera();

  // Keyboard and mouse: isKeyDown while held, wasKeyPressed on the frame it went down, mouse buttons and position
  InputSystem &input();

  // Mouse capture, for mouse-look: captured, the cursor is hidden and held in the window, and InputSystem::
  // getMouseDelta keeps moving at the window's edge. It is the same switch as Settings' "Cursor lock" and its key
  // (Right Alt), so the editor and a person at the keyboard can still flip it; the pause menu frees the mouse while
  // it is open and puts back what the game asked for when it closes. The engine starts with it captured: a game
  // with menus to click releases it in setup. While captured the game UI and the editor get no mouse.
  void setMouseCaptured(bool captured);
  bool isMouseCaptured();
  // Hides or shows the cursor when it is not captured (a game that draws its own crosshair or cursor). It is shown
  // anyway while the pause menu is open and while the editor's panels are (F2), which need clicking.
  void setCursorVisible(bool visible) { m_cursorVisible = visible; }
  bool isCursorVisible() const { return m_cursorVisible; }

  // Reads a model on a worker thread so a later withModel/createModelEntity of it does not stall the frame
  void preloadModel(std::string_view modelPath);

  Entity createModelEntity(std::string_view name, std::string_view modelPath, glm::vec3 position, glm::vec3 rotation,
                           glm::vec3 scale, uint32_t shaderHandle = 0);

  // Prefer entities().create(name).withLight(Light::...): cutOff and outerCutOff here are cosines, used by spots only.
  // The entity has no rotation, so `direction` is a world direction here (it is local to the entity as for any Light).
  Entity createLightEntity(std::string_view name, glm::vec3 position, glm::vec3 direction, glm::vec3 color,
                           LightType type, float intensity, float cutOff, float outerCutOff);

  void setState(Toggle toggle, bool value);
  bool getState(Toggle toggle);

  // Audio (WAV, MP3, FLAC). Effects pause with the game (the pause menu, the editor's freeze) and follow the time
  // scale. Music pauses with them too (setMusicPausesWithGame(false) keeps it playing through the pause menu) and
  // ignores the time scale.
  // Decodes a sound in the background, so its first play does not wait for the file
  void preloadSound(std::string_view path);
  // Fire-and-forget effect, heard the same anywhere
  // The effect calls return a handle (0: nothing played) to stop or quiet it while it plays; one that ended is
  // simply not found by these.
  uint32_t playSound(std::string_view path, float volume = 1.0f, float pitch = 1.0f);
  // Fire-and-forget effect placed in the world, panned and faded relative to the camera
  uint32_t playSoundAt(std::string_view path, glm::vec3 position, float volume = 1.0f, float pitch = 1.0f,
                       bool occlusion = true);
  void stopSound(uint32_t sound);
  void setSoundVolume(uint32_t sound, float volume);
  bool isSoundPlaying(uint32_t sound);
  // Streams from disk, replacing the music already playing; returns a handle (0: nothing plays) like the effects do.
  // The calls below take it to leave newer music alone; without one (0) they mean the music playing now.
  uint32_t playMusic(std::string_view path, float volume = 1.0f, bool loop = true);
  // Music is a stack (see AudioSystem): playMusic is its base track; pushMusic adds a track over it, and the one with
  // the highest priority (the newest of equals) is audible while the others stay paused where they were. A push or a
  // pop crossfades (a second, or options.fade) and the track below resumes from its cursor. One audible track at a
  // time: no layered stems, no bar-synced transitions or stingers. Returns a handle (0: nothing plays).
  uint32_t pushMusic(std::string_view path, const MusicOptions &options = {});
  // Takes the track off the stack with a crossfade (`fade` seconds, else the track's own); stopMusic cuts it instead
  void popMusic(uint32_t music, std::optional<float> fade = std::nullopt);
  // The handle of the audible track (0: none), and the whole stack, bottom first then the tracks fading out
  uint32_t currentMusic();
  std::vector<MusicState> musicStack();
  void stopMusic(uint32_t music = 0);
  void setMusicVolume(float volume, uint32_t music = 0);
  // False once music that does not loop has ended
  bool isMusicPlaying(uint32_t music = 0);
  // Whether music pauses (where it is) with the game's own pause menu and resumes with it. On by default; off lets
  // music play through the pause menu. (The editor's freeze pauses music either way.)
  void setMusicPausesWithGame(bool enabled);
  bool musicPausesWithGame() const;
  // Whether walls muffle spatial sounds (on by default). Off casts no occlusion rays.
  void setAudioOcclusion(bool enabled);
  bool audioOcclusion() const;
  // Collision layers (bitmask, see CollisionLayers::maskOf) whose static and kinematic bodies muffle spatial sounds
  void setAudioOcclusionLayers(uint32_t mask);
  uint32_t audioOcclusionLayers() const;
  // The reverb the sound effects go through now: the ReverbZones around the listener, mixed and smoothed (wet 0: none)
  AudioSystem::Reverb audioReverb() const;

  // Scenes (JSON). Saving writes every entity of the scene (not the ones the game created, see isRuntime) with
  // components that have a serializer; see SceneSerializer.
  //
  // Several scene files can be open at once (additive scenes, as in Unity). Every entity a scene file made, and every
  // one the editor makes, belongs to exactly one open scene; the entities the game creates belong to none (they are
  // not saved). One open scene is the active one: new editor entities (add, duplicate, paste, drop, prefab) go to it,
  // and getScenePath/saveScene mean it. A child is always in its parent's scene: parenting an entity under one of
  // another scene moves it (with what is below it) there. Entities of different scenes find each other by name
  // (findEntity), not by file-local links: a parent or a prefab link never crosses scenes.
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
  // Replaces all entities (of every open scene) with the file's, which becomes the only open scene, then calls
  // App::onSceneLoaded. Its models are read on worker threads first, so the current scene keeps running until they
  // are ready; the switch happens at the end of that frame. Clears the undo history.
  void loadScene(std::string_view path);
  // Opens one more scene next to the ones open, keeping their entities. Like loadScene (models first, entities made
  // at the end of the frame, isLoadingScene is true meanwhile) and it calls App::onSceneLoaded with this file's path
  // when done; loadedScenes() then holds it. Loading a file that is already open does nothing (it is logged). The
  // active scene and the active camera stay as they are: a camera this file marks active only takes the view when
  // there was none. Its collision layers merge with the ones in effect. Clears the undo history, like loadScene.
  void loadSceneAdditive(std::string_view path);
  // Destroys the scene's entities (and their children) and closes it, at the end of the frame. The last open scene
  // is never unloaded (loadScene replaces it). If it was the active one, the first still open becomes it; if it held
  // the active camera, the first camera of the open scenes takes over. False if no such scene is open, or it is the
  // only one. Clears the undo history.
  bool unloadScene(std::string_view path);
  // The open scenes' files in the order they were opened (an untitled scene, with no file yet, is ""), and the
  // active one's. getScenePath is the same as getActiveScene.
  std::vector<std::string> loadedScenes() const;
  const std::string &getActiveScene() const { return getScenePath(); }
  // False if that file is not open
  bool setActiveScene(std::string_view path);
  // Loads the Game layer file (player, camera, HUD, managers) into the dedicated Game slot: loaded once before the
  // first scene, survives loadScene, and is reset by editor Stop like everything else. Empty path unloads it.
  bool loadGame(std::string_view path);
  void unloadGame();
  const std::string &getGamePath() const;
  // Loads or unloads an area of the active scene (used for `script` areas: streaming.load / streaming.unload).
  bool loadArea(std::string_view scene);
  bool unloadArea(std::string_view scene);
  // Streaming of scenes by distance (see streamingSystem.h and the README): a world file lists areas (scene files
  // with a bounding box), and while it is on, the areas near the focus are loaded (as additive scenes, in the
  // background, with no loading screen) and the far ones unloaded. `worldPath` is relative to assets/ like a scene
  // path (worlds/demo.json). The focus is an entity, or the active camera when -1. False, with the reason in
  // streamingError() and in the log, when the file is not a valid world (the world that was streaming goes on).
  // App::onSceneLoaded is not called for a streamed area (onAreaLoaded is its callback).
  bool startStreaming(std::string_view worldPath, Entity focus = -1);
  // Stops. What is loaded stays open as plain additive scenes; with `unloadAreas` the streamed areas that are loaded go
  // (not the world's always scenes, and not the active scene)
  void stopStreaming(bool unloadAreas = false);
  bool isStreaming() const;
  // Measures distances from this entity from now on (-1: the active camera)
  void setStreamingFocus(Entity focus);
  // The world's areas now: their scene, state, distance from the focus, bounds and distances; empty when not streaming
  std::vector<StreamingArea> streamingAreas() const;
  // Why the last startStreaming failed ("" after one that worked)
  const std::string &streamingError() const;
  // The editor's World window: the running world as its file says it, its path (assets/worlds/...), and a replacement
  // applied at once (see StreamingSystem::setWorld). Not bound to Lua: the editor is the only user.
  StreamingWorld streamingWorld() const;
  const std::string &streamingWorldPath() const;
  bool setStreamingWorld(const StreamingWorld &world, std::string *error = nullptr);
  // Editor only (the Explorer's pin): a pinned area's scene is kept loaded by streaming until unpinned (see
  // StreamingSystem::pin)
  void pinStreamingArea(std::string_view scene, bool pinned);
  bool isStreamingAreaPinned(std::string_view scene) const;
  // The world a scene file says it streams (see the README, Streaming): when the scene becomes the active one, the
  // world starts with the focus entity named there (the active camera when none is named or none has that name). Only
  // the active scene's world streams; no world stops the streaming it started. A scene is named by its file ("" is the
  // untitled one). setSceneWorld is an undoable scene edit that marks the scene dirty and, when the scene is active,
  // applies at once. Editor only (the Scene section and the World window edit it); it is not bound to Lua.
  SceneWorld sceneWorld(std::string_view path) const;
  bool setSceneWorld(std::string_view path, const SceneWorld &world, bool recordUndo = true);
  // Moves an entity somewhere else in the world (a bonfire warp, a door to another area, a respawn): its position (and
  // rotation, if given) and no velocity left. While a world streams, the game then holds until the areas around the
  // destination are loaded (the areas within their load distance of it, whatever the streaming focus is): the game
  // clock stops (scripts run with a delta of 0, nothing falls), the loading screen shows when that takes longer than
  // its delay, and onTeleported is called when it is over. Without streaming (or with waitForAreas off, or in the
  // editor's frozen game) the move is all, and onTeleported is called in the same frame. A teleport while one waits
  // replaces it (the replaced one's onTeleported is called then; the same entity sent again hears only the last). A
  // scene switch or the editor's Stop drops a waiting teleport without a call. `position` is as Transform::position: in
  // the parent's space for a child (warned), so teleport the root. False if the entity does not exist. Lua:
  // entity:teleport(position, {rotation, wait}); the entity's script gets onTeleported(self) and the game script
  // onTeleported(entity).
  bool teleport(Entity entity, const glm::vec3 &position, const TeleportOptions &options = {});
  // Whether a teleport is waiting for its areas
  bool isTeleporting() const { return m_teleportEntity != -1; }
  void onTeleported(std::function<void(Entity)> listener);
  // Lock-on changes (GameCamera::lockOn): `target` is the new target, -1 when the camera let go (either entity may have
  // been destroyed by the time it is told)
  void onLockChanged(std::function<void(Entity follower, Entity target)> listener);
  // Calls `listener` with the area's scene when it finished loading (its entities are there), and when it is gone, in
  // the frame it happened. Also for an area opened or closed by someone else. Lua: onAreaLoaded(scene) and
  // onAreaUnloaded(scene) in the game script.
  void onAreaLoaded(std::function<void(const std::string &)> listener);
  void onAreaUnloaded(std::function<void(const std::string &)> listener);
  // The box that holds the models of an open scene, in the world: what to put in a world file's "bounds". Nothing if
  // the scene is not open or has no model.
  std::optional<std::pair<glm::vec3, glm::vec3>> sceneBounds(std::string_view path);
  // Moves the entity and everything below it into an open scene (the editor's drag onto a scene in the Scene
  // Explorer). One that has a parent in another scene is detached first (a child lives in its parent's scene), keeping
  // its place in the world. False if the scene is not open or the entity is in none (the game's own).
  bool moveToScene(Entity entity, std::string_view path);
  // Replaces all entities (of every open scene) with a minimal starting scene (a camera and a directional light) that
  // has no file: the scene path is empty and nothing is unsaved. Takes effect at the end of the frame, like loadScene;
  // the editor's File > New Scene. App::onSceneLoaded is not called (there is no file).
  void newScene() { m_newScenePending = true; }
  // Whether a loadScene or loadSceneAdditive is waiting for its models (or for its turn: they are done in order). The
  // loads streaming does (startStreaming) are not counted: they are in the background by design.
  bool isLoadingScene() const;
  // How far the loading is, from 0 to 1: the share of the pending scenes' models that are read (1 when none is
  // loading). The
  // scene's own entities are made in the last frame, in one step, and textures upload as they are first drawn:
  // neither is counted.
  float sceneLoadProgress();
  // The active scene's file, as it was loaded or saved; empty for a scene with no file yet and before any
  const std::string &getScenePath() const;
  // Lets scene files hold game components: include "systems/scene/sceneSerializer.h" and call registerComponent<T>(key)
  // on it. Kept out of this header, so files that include the engine do not compile the JSON library.
  SceneSerializer &getSceneSerializer();
  // Registers a game component by its fields (see componentRegistry.h): saved in scenes under `name`, editable in the
  // Properties panel and listed in Add Component. Chain .field("speed", &Player::speed) on the result.
  template <typename T> ComponentBuilder<T> registerComponent(std::string name) {
    return ComponentBuilder<T>(addReflectedComponent(makeReflectedComponent<T>(std::move(name))));
  }
  const std::deque<ReflectedComponent> &getReflectedComponents() const { return m_reflectedComponents; }
  // Saves the scene after `delaySeconds` of running, with the entities the game created (it is a picture of what the
  // game built); `quitAfter` closes the engine
  void saveSceneAfter(std::string path, float delaySeconds, bool quitAfter = false);

  // Play mode, the editor's Play, Pause and Stop. Running is the default: the app updates as usual. Editing freezes
  // the app and the simulation (time stands still) while the camera and the editor keep working. play() saves every
  // entity and component (game components too) and runs the app from there (Testing); pause() freezes that test
  // (Paused: like Editing, but the saved scene is kept, so edits made there are thrown away by stop()); resume()
  // continues it; stop() puts everything back, calls App::onPlayStopped and returns to Editing. Without a test,
  // pause() freezes a Running game without saving anything (Editing), and resume() unfreezes it. Each takes effect
  // at the start of the next frame.
  enum class PlayMode { Running, Editing, Testing, Paused };
  PlayMode getPlayMode() const { return m_playMode; }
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

  // Prefabs: an entity and its children saved to a file (the same format as scenes, with the entity at the origin)
  // and copied into the scene as often as needed. instantiate puts the copy's root at `position`, turned `rotation`
  // degrees, and returns it (-1 if the file cannot be read). Its models load on the spot: preloadModel them for a
  // prefab spawned during play.
  bool savePrefab(Entity root, std::string_view path);
  Entity instantiate(std::string_view path, glm::vec3 position = glm::vec3(0.0f), glm::vec3 rotation = glm::vec3(0.0f));

  // Game UI (RmlUi). Create data models on the context before loading the documents that bind to them.
  Rml::Context *getUIContext();
  // Loads an RML document (relative to bin/ like models) and shows it unless `show` is false
  Rml::ElementDocument *loadUIDocument(std::string_view path, bool show = true);
  // Inter, Keep Round (bold) and LatoLatin are loaded by default; fonts are used by the family name inside the file
  bool loadUIFont(std::string_view path, bool fallback = false);

  // The pause menu (see engine/pauseMenu.h): a document of the project's (ui/pauseMenu.rml) that Escape opens once it
  // is enabled; the game pauses like with F7, and keys and clicks stay away from the game until it closes.
  // pauseMenu() has all of its options and callbacks; ui().pauseMenu(...) is the game API for the same.
  void enablePauseMenu(bool enabled = true);
  // pauseMenu().open(), close() and isOpen() work from code (a button of your own, a game-over screen), without
  // enablePauseMenu
  PauseMenu &pauseMenu();
  // Menus (engine/menu.h): any document the game shows as a menu; ui().menu(path, options) is the game API
  MenuSystem &menus();
  // The screen shown while a scene loads (engine/loadingScreen.h); ui().loadingScreen(...) is the game API
  LoadingScreen &loadingScreen();

  // The player's options (volumes, window size, graphics...): see engine/playerSettings.h. Saved choices are applied
  // when the game starts, before setup.
  PlayerSettings &settings();

  // Closes the game at the end of this frame
  void quit() { m_quitRequested = true; }
  // Asked when the window is closed (its close button, Cmd+Q, Alt+F4): true keeps the game running, so the editor can
  // ask about unsaved changes first. Never asked by quit() or in a deterministic run.
  void setQuitGuard(std::function<bool()> guard) { m_quitGuard = std::move(guard); }

  // Saved data: progress and settings that stay between runs (see SaveData). The name picks the folder they are kept
  // in, so call setGameName once at start-up ("Game" until then; the Lua runner uses project.json's name). Called in
  // setup, it also applies the player's saved options (settings()) from that game's save, so call it first, before the
  // game's own defaults.
  void setGameName(std::string_view name);
  SaveData &saveData();

  // Save games (engine/gameProgress.h): one playthrough per numbered slot, with the slot's own values, the scene
  // entities the game destroyed (recorded by destroyEntity while the game runs; scenes loaded later come without
  // them) and per-entity state (GameEntity::setSavedState). progress() is the slot in use. Until a game picks a slot
  // nothing is recorded.
  GameProgress &progress();
  // Picks the slot (from 1) and reads it; with autosave the one in use is written first if it changed, without it
  // its unsaved changes are dropped. With the game running, the
  // entities the slot says were destroyed leave the open scenes too (pick the slot before loading the level: the
  // ones another slot destroyed do not come back). False for a slot below 1.
  bool useSaveSlot(int slot);
  // Autosave, on by default: the slot saves itself as in Dark Souls, written within kAutosaveSeconds (real time,
  // while the game runs) of a change, and when the game quits. Off: only writeSave() writes it (bonfires,
  // checkpoints), and quitting or switching slots without saving loses what changed since. An editor test session
  // (Play) never autosaves: Stop throws its progress away.
  static constexpr float kAutosaveSeconds = 1.0f;
  void setAutosave(bool enabled) { m_autosave = enabled; }
  bool autosave() const { return m_autosave; }
  // Writes the saved data (save.json) and the slot in use, noting the active scene in the slot; true if both worked
  // (no slot in use counts as worked)
  bool writeSave();
  // The name scenes have in save slots: the active scene's file, relative to the executable's folder ("" for none)
  std::string savedSceneName() const;
  // The same for the scene an entity belongs to ("" for a runtime entity, or a scene with no file yet)
  std::string savedSceneOf(Entity entity) const;

  // Repeatable runs for regression tests: fixed 1/60 s frames, seeded randomness, scene switches and texture
  // uploads that do not depend on background threads. Call before the app is set up.
  void setDeterministic();

  // Runs with vsync off for `seconds` (after a 1 s warm-up), logs frame-time statistics and closes the engine. With
  // `profile`, the profiler's table (CPU and GPU per stage, averaged over the run) is logged after the statistics.
  void runBenchmark(float seconds, bool profile = false);

  // The frame profiler (foundation/profiler.h): CPU time per engine stage and GPU time per render pass. Off by
  // default, and a shipped game then pays one branch per scope. It also records while the editor's Profiler panel or
  // the performance overlay (F5) is up, whatever this says.
  // `gpu` false times the CPU only: the GPU timers cost time of their own on some drivers (macOS), so measure the CPU
  // side without them
  void setProfiling(bool enabled, bool gpu = true) {
    m_profiling = enabled;
    Profiler::global().setGpuTiming(gpu);
  }
  bool isProfiling() const { return m_profiling; }
  // The profile as a tree in drawing order (a row's depth says where it hangs): moving averages in milliseconds and
  // the worst of the last 120 frames; gpuMs is negative where there is no GPU time (not a GPU scope, no timer
  // queries, or the result is not in yet: it comes a few frames after the frame). Empty until a frame was recorded.
  std::vector<ProfileEntry> profile() const;

  // Saves a BMP of the next frame. With a delay, waits that long after start-up; `quitAfter` closes the engine.
  void captureScreenshot(std::string path, float delaySeconds = 0.0f, bool quitAfter = false);

  // The options every game gets on its command line:
  //   --screenshot <file.bmp> [seconds]   save a frame after that long (3 s by default) and quit
  //   --benchmark [seconds]               log frame-time statistics (10 s by default) and quit
  //   --profile                           with --benchmark: also log where the time went (CPU and GPU per stage)
  //   --profile-cpu                       the same with CPU times only (the GPU timers cost time on some drivers)
  //   --save-scene <file.json> [seconds]  save what the game built (after 0 s by default) and quit
  //   --deterministic                     fixed 1/60 s frames and seeded randomness, for repeatable runs
  //   --script <file.lua>                 run a Lua script beside the game (onStart, onUpdate, engine.run), e.g. to
  //                                       drive its menus in a smoke test; a script error is logged like any other
  //   --edit                              open in the editor with the game stopped (Play starts it)
  //   --play                              start the game at once (the default of every game; bin/engine opens in the
  //                                       editor unless told this, or run unattended)
  // parseCommandLine reads them (no window needed, so bad arguments can be reported first) and leaves the rest,
  // in order, to the game; applyCommandLine acts on them, after initialize() and before run().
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
    bool noShaderCache = false; // --no-shader-cache: disable on-disk GL program binary cache
    std::string scriptPath;     // --script, absolute
    bool edit = false;          // --edit
    bool play = false;          // --play
    bool noMcp = false;         // --no-mcp
    int mcpPort = 0;            // --mcp-port (0: the project's port, see startMcp)
    // Nobody is there to press Play: a screenshot, a benchmark, a scripted or deterministic run...
    bool unattended() const {
      return deterministic || benchmarkSeconds > 0.0f || !screenshotPath.empty() || !saveScenePath.empty() ||
             !scriptPath.empty();
    }
    std::vector<std::string> arguments; // everything else, argv[0] left out
  };
  // With the developer's tools off (developerTools.h: a game exported for players), every argument is the game's
  static CommandLine parseCommandLine(int argc, char **argv);
  // The editor, the debug keys and the command line options (see developerTools.h): before parseCommandLine
  static void setDeveloperTools(bool enabled);
  static bool developerTools();
  static const char *commandLineHelp();
  void applyCommandLine(const CommandLine &commandLine);

  // The editor's MCP server (mcp/mcpService.h), which lets AI assistants (Claude Code, Cursor...) see and edit
  // this engine: http://127.0.0.1:<port>/mcp. applyCommandLine starts it in development builds, except in unattended
  // runs (--deterministic, --screenshot...) and with --no-mcp, on --mcp-port, else the port the project's .mcp.json
  // names (the launcher picks one per project), else 47621 or the next free one. `port` 0: any free port.
  bool startMcp(int port);
  void stopMcp();
  int mcpPort() const; // 0 when not listening

  void setWindowTitle(std::string_view title);

  // Window and render resolution. Sizes are in window units (what SDL calls the window size: points on a Retina
  // screen, pixels elsewhere); the framebuffer behind the window has pixelDensity times as many pixels.
  struct WindowConfig {
    int width = 0; // 0 for either: the default size (DEFAULT_SCREEN_WIDTH x HEIGHT, grown on a scaled display)
    int height = 0;
    bool fullscreen = false;
    float renderScale = 1.0f;
  };
  // The game's window, as project.json's "window" describes it (the Lua runner reads it). Call it before initialize()
  // and the window is created at that size, with no visible resize; called later (in setup) it resizes the window.
  // What the player chose or left behind in an earlier run (the pause menu's options, the size and place the window
  // was closed at) still comes after it. Ignored by deterministic runs, which keep a fixed window and render scale.
  void configureWindow(const WindowConfig &config);
  // Resizes the window; the call returns once it has the new size. Does nothing for a size that is not positive. In
  // fullscreen it is the size the window takes when it leaves it.
  void setWindowSize(int width, int height);
  glm::ivec2 windowSize();
  // Window sizes that fit the display the window is on (usable area: no taskbar or menu bar, and room for the title
  // bar), smallest first: the common 16:9 sizes (the display's own is what fullscreen is for); on a display smaller
  // than all of them, the window's current size. Never empty.
  std::vector<glm::ivec2> resolutions();
  // The 3D scene is drawn at the framebuffer's pixels times this scale (0.5 to 2, clamped; 1 by default) and
  // stretched onto the window with linear filtering: below 1 is faster, above 1 sharper (supersampling). The editor
  // and the game UI keep drawing at the framebuffer's own size.
  void setRenderScale(float scale);
  float renderScale();
  // The scene's size in pixels now: the framebuffer's times the render scale (the current one, see dynamic resolution)
  glm::ivec2 renderResolution();
  // Dynamic resolution (graphicsSettings.h, rendering/dynamicResolution.h), off by default: while on, the scene is
  // drawn below the render scale (never above it) when the GPU cannot keep up with settings.targetFps, down to
  // settings.minScale, and goes back up when there is room. The settings are clamped. Deterministic runs keep the
  // render scale whatever the settings say. currentRenderScale() is what it is drawn at now (renderScale() without it).
  void setDynamicResolution(const DynamicResolutionSettings &settings);
  DynamicResolutionSettings dynamicResolution() const { return m_dynamicResolutionSettings; }
  float currentRenderScale();
  // Baked lighting (components/lightmap.h, components/lightProbeVolume.h): works out the light that the static models
  // (isStaticModel) get and bounce from the mixed and baked lights (Light::mode) and the sky, for the open scenes'
  // lightmaps and light probe volumes, and writes it to assets/lighting/<scene file name>/<entity name>.lightmap and
  // .lightprobes; save the scene to keep the paths. bakeLighting does it all before it returns, how many of the two it
  // baked; startLightingBake does it in the background instead (false: nothing to bake), with lightingBakeProgress()
  // from 0 to 1 meanwhile (-1: none). Refused while the editor is testing (Play). clearLighting forgets the baked files
  // (how many; the files stay on disk).
  int bakeLighting();
  bool startLightingBake();
  void cancelLightingBake();
  float lightingBakeProgress() const;
  int clearLighting();
  // Whether a lightmap or volume, a static model, a mixed or baked light or the sky changed since it was baked
  bool isLightingStale(Entity entity);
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
  // Whether what it stands for changed since
  bool isFarModelStale(Entity entity);
  // What it stands for now: the models a bake would take, in entity order (none while its area is not loaded)
  std::vector<Entity> farModelStandsFor(Entity entity);
  // Gives every light of the open scenes a mode; how many changed
  int setAllLightModes(LightMode mode);
  // Antialiasing and upscaling (graphicsSettings.h). Defaults: MSAA 2x on, FXAA off, FSR off.
  // MSAA samples: 0 (off), 2, 4 or 8; other numbers snap down (1 and below are off) and the GPU's maximum caps it.
  // Changing it remakes the scene targets; msaa() is what is in use. The scene's size (renderResolution) is not
  // affected, and neither are shadow maps (single-sample). Cut-out edges (alpha-mask materials, custom shaders that
  // call cutBelow) are smoothed with alpha-to-coverage while it is on.
  void setMsaa(int samples);
  int msaa();
  // FXAA 3.11 on the tone mapped image, before the upscale and the final composite
  void setFxaa(bool enabled);
  bool fxaa();
  // Temporal antialiasing (see rendering/taa.h): smooths over time, so it also calms what shimmers, which MSAA does
  // not, at the cost of a little sharpness (see setTaaSharpness). Off by default; on top of whatever MSAA and FXAA do
  // (with it, MSAA can be off).
  void setTaa(bool enabled);
  bool taa();
  // How much the picture is sharpened while TAA is on, 0 (not at all) to 1; 0.5 by default. FSR, when it upscales,
  // sharpens instead (setFsrSharpness).
  void setTaaSharpness(float amount);
  float taaSharpness();
  // AMD FSR 1 (EASU upscale, RCAS sharpening) in place of the linear stretch while the render scale is below 1; at 1
  // or above it does nothing
  void setFsr(bool enabled);
  bool fsr();
  // RCAS sharpness in stops, 0 (sharpest) to 2, clamped; AMD's default is 0.2
  void setFsrSharpness(float stops);
  float fsrSharpness();
  // The game's antialiasing and upscaling defaults, as project.json's "graphics" describes them (the Lua runner reads
  // it). Call it before initialize() or later (in setup); what the player chose in the pause menu still comes after.
  // Ignored by deterministic runs, which keep the defaults.
  void configureGraphics(const AntialiasingSettings &config);
  // Ambient occlusion (SSAO or GTAO, SsaoSettings::method): contact shadows in the ambient light where objects meet and
  // in creases (never in direct lights or emission). On by default. setSsaoSettings clamps radius (0.05 to 10 world
  // units) and intensity (0 to 4; 0 is off); the scene's Skybox keeps radius and intensity (they come back from
  // ssaoSettings), so a level carries its own, and setSsaoSettings writes them into the scene's Skybox when there is
  // one.
  void setSsao(bool enabled);
  bool ssao();
  void setSsaoSettings(const SsaoSettings &settings);
  SsaoSettings ssaoSettings();
  // Shows the AO alone instead of the image, for tuning in the editor (off by default)
  void setSsaoDebugView(bool enabled);
  bool ssaoDebugView();
  // Screen-space reflections (see rendering/ssr.h): glossy surfaces reflect what is on the screen instead of only the
  // sky and baked probes. SSR runs only when the scene's Skybox enables it AND the player setting allows it (without a
  // Skybox, the player setting alone decides). setSsr sets only the player setting (default on) and never modifies the
  // scene's Skybox; ssrActive reports whether SSR is effectively on for the current scene.
  void setSsr(bool enabled);
  bool ssr();
  bool ssrActive();
  void setSsrSettings(const SsrSettings &settings);
  SsrSettings ssrSettings();
  // Shows the SSR result alone (rgb times its confidence) over the view, for tuning in the editor (off by default)
  void setSsrDebugView(bool enabled);
  bool ssrDebugView();
  // Levels of detail: models far enough that a simplified version of their mesh differs from the original by under
  // about a pixel are drawn with it (Mesh::lodCount, Model::lod). The bias scales that pixel: 1 by default, above 1
  // takes coarser versions sooner (faster, less exact), below 1 later, 0 turns them off. Clamped to 0..8.
  void setLodBias(float bias);
  float lodBias();
  // Impostors: detailed models that are small on the screen are drawn as a picture of themselves on one quad
  // (Model::impostor; see systems/render/impostors.h), which costs next to nothing however many there are. The LOD bias
  // scales how small. On by default; off draws their meshes, to compare.
  void setImpostors(bool enabled);
  bool impostors();
  // Occlusion culling: models hidden behind large opaque ones (walls, floors, big props: Model::occluder) are not drawn
  // by the camera's passes, which saves the most in interiors. Never changes the picture (only models that are fully
  // behind something are skipped; shadows are not affected). On by default; off draws everything the camera could see,
  // to compare. RenderSystem::occlusionStats has what it did in the last frame.
  void setOcclusionCulling(bool enabled);
  bool occlusionCulling();
  // Draws the occlusion buffer (the depth image the test uses) in a corner of the view, for finding why a model is or
  // is not culled
  void setOcclusionDebugView(bool enabled);
  bool occlusionDebugView();
  // Colors the scene by how many lights reach each pixel (blue few, red 16 or more), for tuning lights in the editor
  void setLightHeatMap(bool enabled);
  bool lightHeatMap();
  // Borderless fullscreen at the desktop's size; the window comes back at its old size
  void setFullscreen(bool enabled);
  bool isFullscreen();

  // Material utilities
  // `submesh` of -1 applies to every submesh of the entity.
  void setEmission(Entity entity, glm::vec3 color, float strength, int submesh = -1);
  void setTexture(Entity entity, TextureSlot slot, std::string_view path, int submesh = -1);
  void setMetallic(Entity entity, float metallic, int submesh = -1);
  void setRoughness(Entity entity, float roughness, int submesh = -1);
  void setUnlit(Entity entity, bool unlit, int submesh = -1);
  void setScreenReflections(Entity entity, bool enabled, int submesh = -1);
  void setRefraction(Entity entity, float refraction, int submesh = -1);
  void setHeightScale(Entity entity, float scale, int submesh = -1);
  void setSolidColor(Entity entity, glm::vec3 color, int submesh = -1);
  void setPartVisible(Entity entity, bool visible, int submesh = -1);
  bool isPartVisible(Entity entity, int submesh = -1);

  // Same, addressing a part by name (an OBJ object/group or glTF node); logs a warning if there is none
  void setEmission(Entity entity, glm::vec3 color, float strength, std::string_view part);
  void setTexture(Entity entity, TextureSlot slot, std::string_view path, std::string_view part);
  void setMetallic(Entity entity, float metallic, std::string_view part);
  void setRoughness(Entity entity, float roughness, std::string_view part);
  void setUnlit(Entity entity, bool unlit, std::string_view part);
  void setScreenReflections(Entity entity, bool enabled, std::string_view part);
  void setRefraction(Entity entity, float refraction, std::string_view part);
  void setHeightScale(Entity entity, float scale, std::string_view part);
  void setSolidColor(Entity entity, glm::vec3 color, std::string_view part);
  void setPartVisible(Entity entity, bool visible, std::string_view part);
  bool isPartVisible(Entity entity, std::string_view part);

private:
  // A teleport (see teleport): the entity moved, waiting for its areas (-1: none); finished in updateTeleport, each
  // frame after streaming, or at once when there is nothing to wait for
  Entity m_teleportEntity = -1;
  bool m_sceneCame = false;        // this frame
  bool m_lastLoadStreamed = false; // the last scene that came is an area loaded by distance during play
  bool m_holdingStartup = false;   // scene startup or editor Play waiting for focus's areas to load
  std::vector<std::function<void(Entity)>> m_teleportListeners;
  std::vector<std::function<void(Entity, Entity)>> m_lockListeners;
  void updateTeleport();
  void finishTeleport(Entity entity);
  void beginStartupHold();
  void updateStartupHold();
  bool isHoldingForAreas() const { return m_teleportEntity != -1 || m_holdingStartup; }
  float teleportProgress() const;
  // The Skybox the scene uses (the first visible one, made if there is none), or null
  Skybox &sceneSky();
  const Skybox *findSceneSky();

  float m_screenWidth;
  float m_screenHeight;
  uint32_t m_baseShaderHandle = 0;

  // Component access (private): builders and internals should use this.
  template <typename T, typename... Args> T &addComponent(Entity entity, Args &&...args) {
    return m_componentManager.addInPlace<T>(entity, std::forward<Args>(args)...);
  }

  CollisionLayers m_layers; // before the systems that read it
  EntityManager m_entityManager;
  ComponentManager m_componentManager;
  SystemManager m_systemManager;
  GameUI m_ui{*this};
  GameCamera m_camera{*this};
  GameTime m_time{*this};
  GameTween m_tween{*this};

  App *m_app = nullptr;
  bool m_shutdown = false;
  bool m_deterministic = false;
  std::function<bool()> m_quitGuard;
  // --deterministic was on the command line: known before the window exists, which setDeterministic comes too late for
  static inline bool s_deterministicRun = false;
  bool m_initialized = false;
  bool m_windowShown = false;            // the window was put in place and shown: its size is worth remembering
  Renderer &renderer();                  // the render system's
  AntialiasingSettings m_graphicsConfig; // from configureGraphics before initialize()
  DynamicResolutionSettings m_dynamicResolutionSettings;
  DynamicResolution m_dynamicResolution;
  GpuFrameTimer m_gpuFrameTimer;
  void updateDynamicResolution(); // before the frame is drawn
  WindowConfig m_windowConfig;    // from configureWindow before initialize()
  // Puts the window where it was last time and shows it; the window starts hidden for this
  void startWindow();
  // Keeps the window's size and place for the next run
  void rememberWindow();

  struct ScreenshotRequest {
    std::string path;
    float delay = 0.0f;
    bool quitAfter = false;
  };
  std::optional<ScreenshotRequest> m_screenshot;
  std::optional<ScreenshotRequest> m_sceneSave;

  // Per-area environment music stack handle (pushed on enter, popped on exit or stop)
  uint32_t m_areaMusicHandle = 0;
  std::string m_areaMusicPath;
  float m_areaMusicFade = 1.5f;
  void updateAreaEnvironment();

  PlayMode m_playMode = PlayMode::Running;
  std::optional<PlayMode> m_requestedPlayMode;
  // Everything a scene is made of, for Play/Stop and the undo history
  struct SceneSnapshot {
    ComponentManager::Snapshot components;
    EntityManager entities;
    CollisionLayers layers;
    Entity activeCamera = -1;
    uint64_t sequence = 0; // undo history only: the step's number (see Engine::undoSequence); it moves with the step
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
  SceneSnapshot captureScene();
  // Replaces the scene with the snapshot's and refreshes what depends on it (camera, lights, render caches, physics)
  // `dropRuntime`: Stop, which leaves out what the game had created before Play
  // `wholeScenes`: Stop, which also brings back which scenes are open and the active one (undo keeps those)
  void restoreScene(SceneSnapshot snapshot, bool dropRuntime = false, bool wholeScenes = false);
  // Everything (every scene, with `includeRuntime` the game's entities too) into one file, touching no scene's state
  bool writeScene(std::string_view path, bool includeRuntime);
  // Writes one open scene to `path` and makes it its file
  bool saveSceneTo(int scene, std::string_view path);
  // Keeps every material a snapshot (Play's, the history's, the open checkpoint's) refers to alive, and counted as
  // used, so changing one in the scene copies it first
  void refreshPinnedMaterials();
  std::unique_ptr<SceneSnapshot> m_playSnapshot;
  void applyPlayModeRequest();

  struct Checkpoint {
    SceneSnapshot snapshot;
    std::string fingerprint;
  };
  enum class HistoryRequest { Undo, Redo };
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
  void markSceneClean(int scene);
  void refreshDirty() const;
  void markUnmarkedScenes() const;
  // Captures a cubemap into memory, and with `write` to its baked file too (see bakeCubemap)
  bool captureCubemap(Entity entity, bool write);
  std::string cubemapFile(Entity entity);
  struct LightingBake;      // one under way
  struct LightingBakeSetup; // gathers what one starts from
  std::shared_ptr<LightingBake> m_lightingBake;
  struct FarModelBake;
  std::shared_ptr<FarModelBake> m_farModelBake;
  std::unordered_map<Entity, std::vector<Entity>> m_farModelParts; // of the ones shown
  std::unordered_set<std::string> m_farModelFiles;                 // made or replaced since the start
  int m_farModelFrame = 0;
  bool m_farModelsDrawn = false; // in the last frame there were some
  struct FarModelGroup {
    Entity group = -1;
    int scene = -1;
    bool loaded = true;
  };
  FarModelGroup farModelOf(Entity entity);
  std::vector<Entity> farModelParts(Entity entity);
  uint64_t farModelHash(Entity entity, const std::vector<Entity> &parts);
  bool finishFarModelBake();
  void updateFarModels(); // before the frame is drawn
  std::string lightingFile(Entity entity, const std::string &current, const char *extension);
  uint64_t lightingSceneHash();
  std::unordered_map<Entity, std::pair<uint64_t, uint64_t>>
      m_terrainHashes; // a Terrain's edit, and its contentHash then
  uint64_t lightmapHash(Entity entity);
  uint64_t lightVolumeHash(Entity entity);
  int finishLightingBake();  // how many volumes and lightmaps it wrote
  void updateLightingBake(); // before the frame is drawn
  static constexpr float kPrefabPollSeconds = 0.5f;
  float m_prefabPollTime = 0.0f;
  std::vector<std::function<void(const GameEntity &, const std::string &, const std::string &, const std::string &)>>
      m_animationListeners;
  std::vector<std::function<void(const GameEntity &, const AnimationEvent &)>> m_animationEventListeners;
  std::vector<std::function<void(const GameEntity &, const GameEntity &, bool)>> m_navLinkListeners;
  void tellNavLinks();        // the listeners and the scripts of the agents
  float m_previewTime = 0.0f; // seconds in the editor with the game frozen, what custom shaders' `time` shows there
  void applyHistoryRequest();
  void clearHistory();
  // loadScene, loadSceneAdditive and unloadScene asked for, done in order at the end of a frame; a loadScene
  // drops the ones before it
  struct PendingScene {
    enum class Kind { Replace, Additive, Unload };
    Kind kind = Kind::Replace;
    std::string path;
    std::vector<std::string> models, textures, lightmaps; // being read in the background
    // The file, read and parsed on a worker thread: what it needs is known (and being read) once it is `prepared`
    std::shared_ptr<SceneRead> read;
    bool prepared = false;
    // Whether the collision shapes of its bodies were asked for, which takes its models, and the work on them
    bool shapesAsked = false;
    std::shared_ptr<PhysicsSystem::PreparedShapes> shapes;
    // A streamed area during play opens its material files over the frames before its entities come (each makes its
    // textures on the GPU): the files, and how many of them were looked at so far
    std::vector<std::string> materials;
    size_t materialsOpened = 0;
    // Asked for by streaming: no loading screen, and the navigation map is updated under the bounds only
    bool streamed = false;
    // Loaded as an area of the active scene (always, distance, or script): never fires App::onSceneLoaded
    bool isArea = false;
    glm::vec3 boundsMin{0.0f}, boundsMax{0.0f};
  };
  std::deque<PendingScene> m_pendingScenes;
  void queueScene(PendingScene request);
  // loadSceneAdditive and unloadScene for the streaming system: false when there is nothing to do
  bool queueStreamed(PendingScene::Kind kind, const std::string &path, const glm::vec3 &min, const glm::vec3 &max);
  // Loads an `always` area non-streamed (loading screen waits) without registering it as a dynamic `script` area
  void queueAlwaysArea(const std::string &path);
  void preparePendingScenes();
  // Starts building the collision shapes of a scene whose models are loaded
  void prepareShapes(PendingScene &request);
  bool willBeOpen(const std::string &key) const;
  bool m_newScenePending = false;
  std::deque<ReflectedComponent> m_reflectedComponents; // a deque: the builder and the serializer keep references
  ReflectedComponent &addReflectedComponent(ReflectedComponent component);
  void applyPendingScene();
  void openNewScene();
  bool isReady(PendingScene &request);
  void unloadPending(const PendingScene &request);
  void openPending(PendingScene request);
  void updateNavigation(const PendingScene &request);
  void forgetSavedScenes();
  // Notes what each open scene uses (the game layer apart), or one, for when it closes (ResourceSystem::sceneClosed)
  void noteSceneAssets(int scene);
  std::vector<int> noteOpenScenes(); // their ids
  // Frees what the scenes that closed used and nothing does now, when nothing could bring it back or is about to need
  // it
  void releaseClosedScenes();
  // Destroys the open scene's entities the save slot says the game destroyed (-1: every open scene); only while the
  // game runs, never in the editor's Editing
  void applySavedProgress(int scene = -1);
  int m_playSlot = 0; // the save slot in use at Play, back at Stop
  // sweepHitbox's hurtboxes (RagdollSettings::hurtboxes): drops the hits of characters that have them from `hits` and
  // adds the ones the blade, from its old pose to its new one, makes on their bones' capsules
  void hurtboxHits(std::vector<RayHit> &hits, const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                   const glm::vec3 &toStart, const glm::vec3 &toTip, float radius, const QueryOptions &query);
  float m_autosaveWait = 0.0f; // real seconds since the slot changed, toward the next autosave
  bool m_autosave = true;
  bool m_screenshotKeyDown = false;
  bool m_quitRequested = false;
  bool m_cursorVisible = true;
  uint64_t m_frameStartNs = 0;

  struct Benchmark {
    double duration = 10.0;
    double warmup = 1.0;
    double elapsed = 0.0;
    uint64_t lastFrame = 0;
    std::vector<double> firstFrames;
    std::vector<double> frameMs;
    double triangles = 0.0; // summed over the frames measured
    double meshesDrawn = 0.0;
    double occluded = 0.0;    // models occlusion culling skipped
    double occlusionMs = 0.0; // its CPU time
    bool profile = false;     // log the profiler's table at the end
    bool totalsReset = false; // the profiler's averages restarted when the warm-up ended
  };
  bool m_profiling = false;
  std::optional<Benchmark> m_benchmark;
  void recordBenchmarkFrame();

  // Shows an error that is about to close the engine, so it does not just vanish
  void reportFatalError(const std::string &message);
  [[noreturn]] void throwMissingComponent(Entity entity, const std::type_info &type) const;
  void registerSystems();
  bool loadResources();

  void loop(bool &isRunning);
  // `pollInput` is false for a frame drawn from inside the OS's move/resize loop, where events must not be polled
  void update(bool &isRunning, bool pollInput = true);
  // The steps of update, in order
  void updateInput(bool &isRunning, bool pollInput);
  void updateMenus();
  void updateClock();
  void updateEditor();
  void updateGame();
  void updateAutosave();
  void updateScenes();
  void updateBodies();
  void updateAnimation();
  void tellAnimationEvents(); // the listeners and the scripts, of state changes too
  void updateCameraRigs();
  void updateSceneSave(); // --save-scene
  void render();

  // While the OS moves or resizes the window it runs its own loop inside the event pump, and the main loop is stuck.
  // SDL sends EXPOSED repeatedly from that loop; the watch draws a frame from it so the game keeps running.
  static bool SDLCALL onSdlEvent(void *userdata, SDL_Event *event);
  void runFrameInEventPump();
  bool m_loopRunning = false;
  bool m_inLiveFrame = false;
  std::exception_ptr m_liveFrameError; // thrown in the watch, which SDL's C code must not unwind through
};
