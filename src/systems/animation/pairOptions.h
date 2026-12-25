#pragma once
// What GameEntity::pair and entity:pair are asked to do (see PairSystem).

#include <glm/glm.hpp>
#include <string>

struct PairOptions {
  // What each of them plays, from its start: a state of its animation state machine, or else a clip. Neither: it goes
  // on with what it plays.
  std::string state, clip;
  std::string targetState, targetClip;
  // Where the target is, on the ground (y is not used), as seen by the one who pairs: -z is ahead of it
  glm::vec3 offset{0.0f, 0.0f, -1.0f};
  float turn = 180.0f;      // how far the target is turned from the way it faces: 180 face to face, 0 its back to it
  bool bringTarget = false; // the target goes to its place, instead of the one who pairs
  float blend = 0.15f;      // seconds it takes to get there
  float fade = 0.1f;        // seconds the animations take to come in
  // Off: once in place each goes where its own root motion takes it
  bool hold = true;
};
