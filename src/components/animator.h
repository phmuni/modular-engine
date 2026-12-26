#pragma once
// Plays a clip of the entity's animated model (glTF animations). GameEntity::play switches clips with a
// crossfade; the AnimationSystem advances `time` and poses the skeleton each frame.

#include <string>
#include <vector>

// What a playback does with the horizontal movement of its clip's root bone (see docs/animation.md, "Root motion"):
// `enabled` takes it out of the pose and gives it to the character instead, times `scale`; `rotation` does the same
// with the root's turn about the vertical axis. Set by a state machine's states (`"rootMotion"`) or by a manual play.
struct RootMotion {
  bool enabled = false;
  float scale = 1.0f;
  bool rotation = false;
};

// A clip of a blend, with how much of the pose is its own (a blend's shares add up to 1)
struct ClipShare {
  std::string clip;
  float share = 0.0f;
  float speed = 1.0f; // its own pace: at 2 its cycle counts as half as long in the length of the blend's
};

struct Animator {
  std::string clip;   // the clip playing, by name; empty: the model's first
  float time = 0.0f;  // seconds into it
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
};
