#pragma once
// Camera follow: put it on the active camera's entity to have the camera trail another entity. CameraSystem moves the
// camera after physics and the game's update, so it does not jitter behind a character. Engine::camera().follow
// adds one; scene files keep it and the Properties panel edits it.
//
// The free camera (Settings) switches the rig off, like it does for GameCamera::lookAt, and a lookAt called in a frame
// wins over the rig for that frame (the rig then picks up from where the camera was left).

#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>
#include <string>

struct CameraRig {
  // What it follows, by Name (entity numbers change from run to run, names survive a scene file). Empty: nothing.
  std::string target;
  // Where the camera sits from the target: x to its right, y up, z behind it
  glm::vec3 offset{0.0f, 4.0f, 7.0f};
  float lookAhead = 0.0f;         // the camera looks this far in front of the target, along its facing
  float positionSmoothing = 0.0f; // seconds the camera takes to catch up with where it should be; 0: stays rigid
  float rotationSmoothing = 0.0f; // the same for the target's facing and the point looked at
  bool followRotation = true;     // the offset turns with the target (behind it); off: the offset is in world axes

  // Comes closer when a wall (a static or kinematic body, or terrain) is between the target and where it should be, at
  // once, and goes back smoothly when it is clear. Characters and loose things do not move it.
  bool avoidWalls = false;

  // Orbit: turn around the target with the mouse (while the cursor is captured, or the right button is held) and
  // the gamepad's right stick, on top of the target's own facing
  bool orbit = false;
  float orbitSensitivity = 0.15f; // degrees per pixel of mouse movement
  float orbitSpeed = 120.0f;      // degrees per second at full stick

  // Lock-on (GameCamera::lockOn): the camera keeps a target in view from behind the followed entity. lockOn() with
  // no target picks, among the entities tagged `lockTag` within `lockRange` of the followed one and in sight, the one
  // nearest the middle of the screen. While locked, a quick mouse flick or the right stick pushed to a side switches
  // to the next one that way (instead of orbiting). It lets go by itself when the target is gone, loses the tag,
  // gets farther than `lockBreakRange`, or stays out of sight (behind a wall) for `lockLostSight` seconds.
  std::string lockTag = "lockable";
  float lockRange = 15.0f;
  float lockBreakRange = 20.0f;
  float lockHeight = 0.5f;    // the point looked at, this far above the target's position (a character's: its middle)
  float lockLostSight = 2.0f; // seconds

  // Runtime state, not saved
  Entity targetEntity = -1;
  std::string resolvedName; // the `target` that targetEntity was found for
  bool primed = false;      // false: the next update puts the camera right where it should be
  float retryTimer = 0.0f;  // between searches for a target that is not there
  float yaw = 0.0f;         // the facing the camera follows (degrees), smoothed
  glm::vec3 focus{0.0f};    // the point looked at, smoothed
  glm::vec3 position{0.0f}; // where the camera is, smoothed (before avoidWalls)
  float reach = 1.0f;       // avoidWalls: how much of the way from the target to `position` it goes
  float orbitYaw = 0.0f;
  float orbitPitch = 0.0f;
  Entity lockEntity = -1;     // the lock-on target, -1 for none
  Entity lockFollower = -1;   // what the rig followed when it locked: following another lets go
  bool lockByTag = true;      // picked by its tag: losing it lets go (a target given by hand needs none)
  float lockUnseen = 0.0f;    // seconds the target has been out of sight
  float lockFlick = 0.0f;     // mouse movement sideways, fading, toward a switch
  bool lockStickArmed = true; // the stick came back to the middle since the last switch
  float lockCooldown = 0.0f;  // seconds before a flick can switch again (one flick, one switch)
};
