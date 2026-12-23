#pragma once
// The panels of the Animator window (see animatorWindow.cpp), each drawn by a class of its own: what one frame of the
// window shows, which they share, and how to draw each.

#include "components/animationStateMachine.h"
#include "editor/animatorDocument.h"
#include "engine/engine.h"
#include "systems/animation/animationSystem.h"
#include <imgui/imgui.h>
#include <string>
#include <vector>

// What the window's panels work on in one frame
struct AnimatorFrame {
  Engine &engine;
  AnimationSystem &animation;
  AnimatorDocument &doc;
  AnimatorView &view;
  std::string &error; // why the last edit was refused
  // The preview entity's: its machine (null without one), and its model's clips and bones
  AnimationStateMachine *machine = nullptr;
  std::vector<std::string> clips, bones;
  std::string layer;  // the one on the canvas
  float scale = 1.0f; // the UI scale: sizes in the design's pixels times this

  // The machine's state in the layer, and how far through its clip; the canvas fills these in
  struct Live {
    std::string state;
    float time = 0.0f;
  } live;
  bool ownsKeys = false; // the canvas or the window has the keyboard
  bool windowFocused = false;

  // Keeps the reason of an edit that was refused; whether it was made
  bool report(bool ok, const std::string &why) {
    error = ok ? std::string() : why;
    return ok;
  }
};

void drawAnimatorParams(AnimatorFrame &frame, ImVec2 size);
void drawAnimatorCanvas(AnimatorFrame &frame, ImVec2 size);
void drawAnimatorInspector(AnimatorFrame &frame, ImVec2 size);
void drawAnimatorTimeline(AnimatorFrame &frame, float height);

// A panel's drawing starts from this: the frame's things by name, and what they all ask of the document
class AnimatorPanel {
protected:
  using json = nlohmann::ordered_json;

  explicit AnimatorPanel(AnimatorFrame &frame)
      : frame(frame), engine(frame.engine), animation(frame.animation), doc(frame.doc), view(frame.view),
        machine(frame.machine), clips(frame.clips), bones(frame.bones), layer(frame.layer), scale(frame.scale),
        live(frame.live), windowFocused(frame.windowFocused), io(ImGui::GetIO()) {}

  bool report(bool ok, const std::string &why) { return frame.report(ok, why); }

  // The document's parameters and the layer's states. Asked for each time: an edit may move them in memory
  const json &params() const { return doc.document().contains("params") ? doc.document()["params"] : kNoObject; }
  const json &states() const { return listOf("states"); }
  const json &transitions() const { return listOf("transitions"); }

  static std::string typeOf(const json &spec) {
    return spec.is_string() ? spec.get<std::string>() : spec.value("type", std::string("float"));
  }
  // The parameters that are floats (blends and layer weights read these)
  std::vector<std::string> floatParams() const {
    std::vector<std::string> names;
    for (auto it = params().begin(); it != params().end(); ++it)
      if (typeOf(it.value()) == "float")
        names.push_back(it.key());
    return names;
  }
  // The clip a state plays (its clip, or the first clip of its blend), for the duration of its progress
  static std::string clipOf(const json &state) {
    if (state.contains("blend") && state["blend"].value("clips", kNoArray).is_array() &&
        !state["blend"]["clips"].empty())
      return state["blend"]["clips"][0].value("clip", std::string());
    return state.value("clip", std::string());
  }

  static constexpr const char *kAnyState = "any";
  inline static const json kNoObject = json::object();
  inline static const json kNoArray = json::array();

  AnimatorFrame &frame;
  Engine &engine;
  AnimationSystem &animation;
  AnimatorDocument &doc;
  AnimatorView &view;
  AnimationStateMachine *const machine;
  const std::vector<std::string> &clips, &bones;
  const std::string &layer;
  const float scale;
  AnimatorFrame::Live &live;
  bool &windowFocused;
  const ImGuiIO &io;

private:
  const json &listOf(const char *key) const {
    const json *set = doc.layer(layer);
    return set && set->contains(key) && (*set)[key].is_array() ? (*set)[key] : kNoArray;
  }
};
