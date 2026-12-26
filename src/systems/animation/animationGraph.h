#pragma once
// The definition of an animation state machine, read from a JSON file (see docs/animation.md, "Animation state
// machines"): what the AnimationStateMachine component's `path` names. A graph is only data; the AnimationSystem runs
// it.

#include "components/animator.h"
#include <glm/glm.hpp>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <utility>
#include <vector>

struct AnimationGraph {
  enum class ParamType { Float, Bool, Trigger };
  // Where a parameter's value comes from on its own each frame, for an entity with a CharacterController
  enum class Source { None, Speed, ForwardSpeed, SideSpeed, VerticalSpeed, Grounded };
  enum class Op { Greater, Less, GreaterEqual, LessEqual, Equal, NotEqual, IsTrue, IsFalse, Triggered };

  struct Param {
    ParamType type = ParamType::Float;
    float initial = 0.0f;
    Source source = Source::None;
  };
  struct BlendPoint {
    std::string clip;
    float speed = 1.0f;
    glm::vec2 at{0.0f}; // the values of the parameters at which this clip plays alone (y: 0 with one parameter)
  };
  // A moment (`at`) or a window (`from` to `to`) of a state's clip the game hears of, as shares of the clip (0 its
  // start, 1 its end; for a blend, of the cycle)
  struct Event {
    std::string name;
    bool window = false;
    float at = 0.0f;
    float from = 0.0f, to = 0.0f;
  };
  struct State {
    std::string name;
    std::string clip;      // empty with a blend: the blend's clips play
    bool empty = false;    // a layer's state that plays nothing (no clip and no blend): the layer contributes nothing
    std::string reference; // an additive layer's reference clip; empty: the first frame of the state's own clip
    float speed = 1.0f;
    bool loop = true;
    // A float parameter that says where in the clip it is, in clips (a blend: cycles), instead of a clock: 0.25 a
    // quarter through, 1.25 the same a lap later when it loops. `speed` does not count then. Empty: the clock.
    std::string timeParam;
    std::string blendParam, blendParamY; // y: empty for a blend by one parameter
    std::vector<BlendPoint> blend;       // ascending by `at`, x first
    std::vector<Event> events;
    RootMotion rootMotion; // the base layer's states only: the clip's root bone moves the character
    bool footIK = true;    // the base layer's states only: foot IK acts in this state (when the graph has it)

    // How much of each clip of the blend plays with the parameters at `value`: shares that add up to 1. One alone at
    // its own point; along one parameter, the two at either side; between points of a plane, the ones around the value.
    void blendShares(glm::vec2 value, std::vector<float> &shares) const;
  };
  struct Condition {
    std::string param;
    Op op = Op::IsTrue;
    float value = 0.0f;
  };
  struct Transition {
    int from = -1; // a state's index; -1: from any state
    int to = 0;
    float fade = 0.2f;           // seconds
    float exitTime = -1.0f;      // the share of the state's clip played before it may fire; negative: no such wait
    std::vector<Condition> when; // all of them hold
  };

  // What the base and every layer are made of: states with the transitions between them
  struct StateSet {
    std::vector<State> states;
    std::vector<Transition> transitions;
    int defaultState = 0;

    int findState(const std::string &name) const;
  };

  // A layer plays its own state machine on top of what is below it, on the nodes its mask lets through
  struct Layer : StateSet {
    std::string name;
    // The nodes it acts on, with a weight each; a node not listed takes that of its nearest listed ancestor, 0 when
    // there is none. Not masked: the whole skeleton.
    bool masked = false;
    std::vector<std::pair<std::string, float>> mask;
    float weight = 1.0f;
    std::string weightParam; // a float parameter that sets the weight instead of the number above
    bool additive = false;
  };

  // Foot IK (docs/characters.md, "Foot IK"): planted feet on uneven ground. Off unless the graph asks for it with
  // "footIK".
  struct FootIK {
    struct Leg {
      std::string hip, knee, foot; // node names: the thigh, the shin and the foot
    };
    bool enabled = false;
    std::vector<Leg> legs; // empty: found by the bones' names (skeletonRoles.h)
    std::string pelvis;    // the node that is lowered so the lower foot reaches; empty: the hips, found by name
    float maxStep = 0.4f;  // how far (world units) above and below the character's feet it looks for ground
  };
  FootIK footIK;

  std::map<std::string, Param> params; // shared by the base and every layer
  StateSet base;                       // the top-level states: the base layer, which is called "base"
  std::vector<Layer> layers;           // in file order, which is the order they are applied in
  std::string rootBone;                // the node whose movement is root motion; empty: found on the model
  bool hasEvents = false;              // some state, in the base or a layer, has animation events

  static constexpr const char *kBaseLayer = "base";

  // Reads a graph; false with the reason in `error` for a file that is not one (unknown state or parameter, no states)
  static bool parse(const nlohmann::json &data, AnimationGraph &graph, std::string &error);
};
