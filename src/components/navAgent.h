#pragma once
// A walker over the navigation map (see NavigationSystem): an entity that goes where it is told, around walls, other
// agents and the map's corners, steered by Detour's crowd. The game asks with GameEntity::moveTo and reads agentState.
//
// With a CharacterController the agent sets the character's `move` each frame, so gravity, steps, slopes and collisions
// still apply and the Transform is the capsule's middle (the agent's feet are half the capsule's height below it).
// Without one the agent moves the Transform itself, along the map's ground, and the Transform is at its feet.
// While it has somewhere to go the agent owns `move`; when it stops, `move` is 0, and until the first moveTo it leaves
// `move` alone, so a script can drive the character by hand on an entity that has the component.
//
// These are the saved settings. Where it goes and the crowd's state live in NavigationSystem and are not saved.

enum class AgentAvoidance { Off, Low, Medium, High }; // how carefully it steers around other agents: costs more time

struct NavAgent {
  float radius = 0.35f;
  float height = 1.8f;
  float maxSpeed = 3.5f;         // units per second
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

  bool operator==(const NavAgent &o) const {
    return radius == o.radius && height == o.height && maxSpeed == o.maxSpeed && maxAcceleration == o.maxAcceleration &&
           stoppingDistance == o.stoppingDistance && avoidance == o.avoidance && separation == o.separation &&
           faceMovement == o.faceMovement && turnSpeed == o.turnSpeed && useLinks == o.useLinks;
  }
};

// Where an agent is in its errand
enum class AgentState {
  Idle,        // nowhere to go (before the first moveTo, or after stopMoving)
  Moving,      // on its way
  Arrived,     // within stoppingDistance of the target
  Unreachable, // no way to the target: it went to the nearest point it can reach (and is there, or on its way)
};
