#pragma once
// The game API for the active camera: where it looks and how wide. Lua's `camera` table is this class (see
// scripting/lua), reached from C++ as engine.camera(). The full component is engine.getActiveCamera().

#include "components/cameraRig.h"
#include <glm/glm.hpp>
#include <optional>

class Engine;
class GameEntity;

class GameCamera {
public:
  explicit GameCamera(Engine &engine) : m_engine(engine) {}

  // Places the camera at `from`, facing `target`. Does nothing while the free camera (Settings) is on, so the
  // engine's own examples and the editor can fly around a game that drives the camera. `up` is what the top of the
  // screen points at (the world's up when left out): lookAt(from, target, vec3(sin(r), cos(r), 0)) rolls the view by r
  // radians around the line of sight, to bank the camera with a ship. A degenerate one (zero, or along the view) is the
  // world's up. A lookAt without `up` straightens the view again.
  void lookAt(const glm::vec3 &from, const glm::vec3 &target, std::optional<glm::vec3> up = std::nullopt);
  glm::vec3 position() const;
  // Trails `target` from behind, as the CameraRig component says (see components/cameraRig.h; `options.target` and
  // the runtime fields are ignored). It adds a rig to the active camera's entity, replacing one that is there, and
  // CameraSystem moves the camera each frame after physics and the game's update, so there is no jitter.
  // Who wins: the free camera (Settings) switches it off, like it does lookAt, and a lookAt in the same frame wins
  // over the rig for that frame; the rig takes over again, from where it should be, when lookAt stops.
  // A scene load replaces the camera entity, so the request (target name and options) is remembered and put on the
  // new scene's active camera after loadScene, before onSceneLoaded. A scene whose camera has a CameraRig of its own
  // keeps it: the code request only applies to a camera without one (the file is the more specific, and it was
  // authored for that level). The request stays remembered, so a later scene without a rig is followed again. The
  // target is found by name, so it follows once the new scene has an entity of that name. stopFollow forgets it.
  void follow(const GameEntity &target, const CameraRig &options = CameraRig());
  void stopFollow();
  bool isFollowing() const;
  // The way it looks, a unit vector (-Z with no camera)
  glm::vec3 forward() const;
  // What the top of the screen points at, a unit vector (the world's up with no camera); a roll shows here
  glm::vec3 up() const;
  // Lock-on (see components/cameraRig.h for how targets are picked, switched and let go): the camera, following an
  // entity, keeps the target in view from behind it. lockOn() picks the target (the lockable entity in range and in
  // sight nearest the middle of the screen); lockOn(target) takes that one. Both return the target, an empty handle
  // when there is none or the camera follows nothing. switchLockTarget goes to the next target to the left
  // (direction < 0) or right (> 0); false when there is none that way. Every change, by these or by the rig itself
  // (a flick, a target gone), is told to the followed entity's script as onLockChanged(self, target) and to the game
  // script as onLockChanged(target), target nil when it let go; C++ listens with Engine::onLockChanged.
  GameEntity lockOn();
  GameEntity lockOn(const GameEntity &target);
  void unlock();
  GameEntity lockTarget() const;
  bool isLocked() const;
  bool switchLockTarget(int direction);
  // Shakes what is seen: up to `degrees` (1 is a blow, 3 an explosion), dying away over `seconds` of real time (a hit
  // stop does not hold it still, the pause does). Shakes add up, to 15 degrees at most. The camera itself does not
  // move: position(), forward() and what follows it stay as they are.
  void shake(float degrees, float seconds = 0.3f, float frequency = 12.0f);
  void stopShake();
  // Vertical field of view in degrees (90 with no camera); the setter ignores values outside 1..179
  float fov() const;
  void setFov(float degrees);
  // How far it sees, in world units (100 with no camera); the setter ignores values outside 1..20000
  float viewDistance() const;
  void setViewDistance(float distance);
  // How far the sun's shadows go (80 unless the camera says otherwise); farther is less sharp up close. 1..2000.
  float shadowDistance() const;
  void setShadowDistance(float distance);

private:
  friend class Engine; // applyRememberedFollow, after a scene load
  // Puts the remembered follow request on the active camera when it has no rig
  void applyRememberedFollow();

  Engine &m_engine;
  std::optional<CameraRig> m_followRequest;
};
