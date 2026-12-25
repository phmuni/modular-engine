#pragma once
// The fields of each component in the Properties panel. The frame around them (the header, its Remove button) and the
// order they come in are the panel's (propertiesPanel.cpp). A component with more to it than fields has a file of its
// own.

#include <SDL3/SDL_video.h>
#include <string>

class CollisionLayers;
class Engine;
struct AnimationStateMachine;
struct AudioSource;
struct CameraRig;
struct CharacterController;
struct Collision;
struct Hitbox;
struct NavAgent;
struct Behavior;
struct ReflectedField;
struct ReverbZone;
struct RigidBody;
struct Script;
struct Skybox;
struct SpringBones;
struct Tags;
struct Trail;
using Entity = int;

namespace ComponentSections {
// sectionsPhysics.cpp
void draw(RigidBody &component, const CollisionLayers &layers);
void draw(Collision &col, const CollisionLayers &layers);
void draw(CharacterController &character, const CollisionLayers &layers);
void draw(NavAgent &agent, Engine &engine, Entity entity);
bool draw(Behavior &behavior, Engine &engine); // whether to open its file in the Behavior Tree window
void draw(Hitbox &hitbox, Engine &engine, Entity entity);
void draw(SpringBones &springs, Engine &engine, Entity entity);

// sectionsScene.cpp
void draw(Skybox &sky, Engine &engine, Entity entity, SDL_Window *window);
void draw(Trail &trail, const Hitbox *hitbox); // `hitbox`: the entity's own, null without one
void draw(AudioSource &src, Engine &engine, Entity entity, SDL_Window *window);
void draw(ReverbZone &zone, Engine &engine);

// sectionsBehavior.cpp
void draw(Tags &component);
void draw(CameraRig &rig, bool freeCamera);
void draw(Script &script, Engine &engine, Entity entity);
// True when "Open in Animator" was pressed
bool draw(AnimationStateMachine &machine, Engine &engine, Entity entity);
// A field of a component a game registered (Engine::registerComponent)
void draw(const ReflectedField &field, void *component);
} // namespace ComponentSections
