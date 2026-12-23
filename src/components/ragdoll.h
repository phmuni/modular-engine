#pragma once
// Per-instance ragdoll settings (docs/characters.md, "Ragdoll"): which ragdoll file the character uses, how heavy its
// bodies are, whether it goes limp as soon as the game runs and how long a get-up blend takes by default. The shape and
// joints of the bodies come from the model's ragdoll file (assets/ragdolls); this component only changes what differs
// between two characters that share a model.
//
// It sits on the character (the entity with the CharacterController) or on its model; the one nearer to the model wins.
// Without it a humanoid still goes limp from script, with the defaults.

#include <string>

struct RagdollSettings {
  std::string
      asset; // a ragdoll file under assets/ (e.g. "ragdolls/boss.json") instead of the model's own; empty: the model's
  float massScale = 1.0f; // multiplies the mass of every body
  bool startLimp = false; // goes limp as soon as the game runs (a corpse placed in the level), not while editing
  float blendBack = 0.5f; // seconds the get-up blend takes when ragdoll(false) is given no blendBack
  // Hurtboxes: weapons (Hitbox sweeps) hit the character's ragdoll capsules, on its bones as the animation poses them,
  // standing or limp, instead of its CharacterController's capsule, and say which bone they hit (SweepHit::bone). No
  // physics bodies are made for it: the capsules are tested against the swept blade.
  bool hurtboxes = false;

  // Runtime state (not saved): whether startLimp has already been carried out for this component
  bool started = false;
};
