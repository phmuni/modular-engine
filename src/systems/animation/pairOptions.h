#pragma once
// What GameEntity::pair and entity:pair are asked to do (see PairSystem).

#include <glm/glm.hpp>
#include <optional>
#include <string>

struct PairOptions {
  // What each of them plays, from its start: a state of its animation state machine, or else a clip. Neither: it goes
  // on with what it plays.
  std::string state, clip;
  std::string targetState, targetClip;
  // Where the target is, as seen by the one who pairs: -z is ahead of it, and y how much higher its feet are. With a y
  // of 0 each stands on the ground there is; with another, the one that goes to its place is held up in the air. Not
  // given: 1 ahead.
  std::optional<glm::vec3> offset;
  // A bone of the one who stays that the other one is held by: its middle goes wherever the bone does, up in the air
  // too. `offset` is then from the bone, in its axes and scale (as in attachTo); not given, it is at the bone.
  std::string bone;
  float turn = 180.0f;      // how far the target is turned from the way it faces: 180 face to face, 0 its back to it
  bool bringTarget = false; // the target goes to its place, instead of the one who pairs
  float blend = 0.15f;      // seconds it takes to get there
  float fade = 0.1f;        // seconds the animations take to come in
  // Off: once in place each goes where its own root motion takes it
  bool hold = true;
};
