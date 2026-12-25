// The Animator window's behaviour around its document: undo and redo of an animator step (through AssetHistory, the
// way the editor applies it), the live reload into a running machine (a state added and reached, the current state
// kept), and the window itself opening on the knight's file and drawing. The document's own rules are in
// animatorDocumentTests.cpp. Nothing here writes into assets/ or tests/fixtures.

#include "components/animationStateMachine.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/animatorDocument.h"
#include "editor/assetHistory.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/stateSystem.h"
#include "testing.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <imgui/imgui.h>
#include <random>
#include <sstream>
#include <string>

namespace {
const std::string kMachine = "../tests/fixtures/animators/machine.json";
const std::string kModel = "models/tentacle/tentacle.glb";

// Vertices in what ImGui drew last frame (the windows, the editor's background lists)
int drawnVertices() {
  const ImDrawData *data = ImGui::GetDrawData();
  return data ? data->TotalVtxCount : 0;
}
} // namespace

TEST_CASE(animator_history_undo_and_redo_restore_the_document_and_its_dirty_flag) {
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  const nlohmann::ordered_json before = doc.document();
  CHECK(!doc.dirty());

  AssetHistory history;
  CHECK(doc.renameState("base", "walk", "stride", error));
  AssetHistory::Step step;
  step.kind = "animator";
  step.asset = doc.asset();
  step.before = before;
  step.after = doc.document();
  step.dirtyBefore = false;
  step.dirtyAfter = true;
  history.push(step, 0);
  const nlohmann::ordered_json after = doc.document();

  // What the editor's apply does for an animator step: the whole document and its flag
  const AssetHistory::Apply apply = [&doc](const AssetHistory::Step &s, bool undo) {
    doc.restore(std::any_cast<nlohmann::ordered_json>(undo ? s.before : s.after));
  };
  CHECK(history.undo(apply));
  CHECK(doc.document() == before);
  CHECK(!doc.dirty());
  CHECK(history.redo(apply));
  CHECK(doc.document() == after);
  CHECK(doc.dirty());
}

TEST_CASE(animator_live_reload_reaches_a_new_state_and_keeps_the_current_one) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  CHECK_EQ(entity.animationState(), std::string("idle"));

  // An edit made in the window: a parameter, a state playing another clip, and a transition that waits for the
  // parameter
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  CHECK(doc.addParam("go", "bool", error));
  CHECK(doc.addState("base", "spin", "Twist", 300.0f, 0.0f, error));
  CHECK(doc.addTransition("base", "any", "spin", error));
  doc.transitionsOf("base").back()["when"] =
      nlohmann::ordered_json::array({nlohmann::ordered_json{{"param", "go"}, {"op", "true"}}});
  doc.touch();
  CHECK(doc.validate().empty());
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(animation.replaceGraph(kMachine, nlohmann::json::parse(doc.document().dump())));

  // The running machine keeps its state (idle still exists), then reaches the new one once the parameter is set
  steps.step(2, [&engine, entity, id]() {
    CHECK_EQ(entity.animationState(), std::string("idle"));
    engine.get<AnimationStateMachine>(id).params["go"] = 1.0f;
  });
  steps.step(3, [entity]() { CHECK_EQ(entity.animationState(), std::string("spin")); });
}

TEST_CASE(animator_live_reload_of_an_invalid_document_is_refused) {
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  CHECK(doc.addTransition("base", "idle", "walk", error));
  doc.transitionsOf("base").back()["when"] =
      nlohmann::ordered_json::array({nlohmann::ordered_json{{"param", "missing"}}});
  CHECK(!doc.validate().empty()); // the parser names the unknown parameter
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(!animation.replaceGraph(kMachine, nlohmann::json::parse(doc.document().dump())));
}

TEST_CASE(animator_window_opens_on_the_knight_and_draws) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI,
                                                               true); // the editor draws (as the other editor tests)
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.openAnimator("games/knight/animators/knight.json", -1);
  steps.step(3, [&editor]() {
    CHECK(editor.animatorShown());
    CHECK(drawnVertices() > 0);
  });
  steps.step(1, [&editor]() {
    // Closing it with nothing unsaved closes it at once
    editor.toggleAnimator();
    CHECK(!editor.animatorShown());
  });
}

namespace {
// A folder of this run for the machine files the tests write (removed at the end)
struct Folder {
  std::filesystem::path path;
  Folder() {
    static int counter = 0;
    const auto ticks = std::random_device{}(); // tests run at the same time: a clock could give two the same
    path = std::filesystem::temp_directory_path() /
           ("animator-window-" + std::to_string(ticks) + "-" + std::to_string(++counter));
    std::filesystem::create_directories(path);
  }
  ~Folder() {
    std::error_code error;
    std::filesystem::remove_all(path, error);
  }
  std::string write(const std::string &name, const std::string &text) const {
    const std::string where = (path / name).string();
    std::ofstream out(where);
    out << text;
    return where;
  }
};

std::string machineText() {
  std::ifstream in(EngineConfig::resolveAsset(kMachine));
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}
} // namespace

TEST_CASE(animator_canvas_keys_leave_the_selected_entity_alone) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  const Entity id = entity.id();
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.selectOnly(id);
  editor.openAnimator(kMachine, -1);
  editor.animatorView().selection = AnimatorView::Selection::State;
  editor.animatorView().name = "walk";
  steps.step(2, []() { ImGui::SetWindowFocus("Animator"); });
  steps.step(2, []() { ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true); });
  steps.step(1, []() { ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false); });
  steps.step(3, [&editor, &engine, id]() {
    CHECK(editor.animatorOwnsKeys());
    CHECK(editor.animatorView().selection == AnimatorView::Selection::None); // the state went
    CHECK(engine.has<Transform>(id));                                        // the entity did not
    CHECK(editor.isSelected(id));
  });
}

TEST_CASE(animator_invalid_save_keeps_the_running_graph) {
  Folder folder;
  const std::string file = folder.write("live.json", machineText());
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(file);
  const Entity id = entity.id();
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(animation.graph(file) != nullptr);
  // The file is saved broken and its time moves on: the next look at the files fails to load it
  folder.write("live.json", "{ \"states\": 5 }");
  std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::seconds(10));
  steps.step(40, [&animation, entity, file]() {
    CHECK(animation.graph(file) != nullptr); // the last version that loaded keeps running
    CHECK_EQ(entity.animationState(), std::string("idle"));
  });
  steps.step(2, [&engine, id]() { CHECK(engine.has<AnimationStateMachine>(id)); });
}

TEST_CASE(animator_replace_with_the_current_state_removed_keeps_params_and_restarts_at_default) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  engine.get<AnimationStateMachine>(id).params["speed"] = 0.7f;
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  CHECK(doc.deleteState("base", "idle", error)); // the state the machine is in, and the default
  const std::string next = doc.defaultOf("base");
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(animation.replaceGraph(kMachine, nlohmann::json::parse(doc.document().dump())));
  steps.step(2, [&engine, entity, id, next]() {
    CHECK_EQ(entity.animationState(), next);
    CHECK_NEAR(engine.get<AnimationStateMachine>(id).params["speed"], 0.7f, 1e-5f);
  });
}

TEST_CASE(animator_replace_with_a_layer_count_change_keeps_the_machine_running) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  // The steps run after this function returns: what they use is owned by them, not a local
  auto doc = std::make_shared<AnimatorDocument>();
  std::string error;
  CHECK(doc->open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(doc->addLayer("extra", error));
  CHECK(animation.replaceGraph(kMachine, nlohmann::json::parse(doc->document().dump())));
  const size_t withExtra = doc->layerNames().size() - 1;
  steps.step(3, [&engine, entity, id, withExtra]() {
    CHECK_EQ(engine.get<AnimationStateMachine>(id).layers.size(), withExtra);
    CHECK_EQ(entity.animationState(), std::string("idle"));
  });
  steps.step(1, [&animation, doc]() {
    std::string removal;
    doc->deleteLayer("extra", removal);
    animation.replaceGraph(kMachine, nlohmann::json::parse(doc->document().dump()));
  });
  steps.step(3, [&engine, entity, id, doc]() {
    CHECK_EQ(engine.get<AnimationStateMachine>(id).layers.size(), doc->layerNames().size() - 1);
    CHECK_EQ(entity.animationState(), std::string("idle"));
  });
}

TEST_CASE(animator_renaming_a_param_keeps_the_running_value) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  engine.get<AnimationStateMachine>(id).params["speed"] = 0.4f;
  engine.getSystemManager().getSystem<AnimationSystem>().renameParameter(kMachine, "speed", "pace");
  const AnimationStateMachine &machine = engine.get<AnimationStateMachine>(id);
  CHECK(machine.params.count("pace") == 1);
  CHECK(machine.params.count("speed") == 0);
  CHECK_NEAR(machine.params.at("pace"), 0.4f, 1e-5f);
}

// --- The timeline: undo of a drag, a moved event heard at its new time, and the strip drawn
// ----------------------------

TEST_CASE(animator_event_drag_is_one_undo_step_and_undo_puts_the_event_back) {
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  // The machine has no events: add one, then drag it (several document writes, one step as the window records it)
  CHECK(doc.addEvent("base", "walk", "step", false, 0.4f, error));
  const nlohmann::ordered_json before = doc.document();
  CHECK(doc.setEventAt("base", "walk", 0, 0.5f, error));
  CHECK(doc.setEventAt("base", "walk", 0, 0.6f, error));
  CHECK(doc.setEventAt("base", "walk", 0, 0.7f, error));
  const nlohmann::ordered_json after = doc.document();

  AssetHistory history;
  AssetHistory::Step step;
  step.kind = "animator";
  step.asset = doc.asset();
  step.before = before;
  step.after = after;
  step.dirtyBefore = true;
  step.dirtyAfter = true;
  history.push(step, 0);
  const AssetHistory::Apply apply = [&doc](const AssetHistory::Step &s, bool undo) {
    doc.restore(std::any_cast<nlohmann::ordered_json>(undo ? s.before : s.after));
  };
  CHECK(history.undo(apply));
  CHECK(doc.document() == before);
  CHECK(history.redo(apply));
  CHECK(doc.document() == after);
}

TEST_CASE(animator_event_moved_on_the_timeline_fires_at_its_new_time_after_the_live_reload) {
  // The fixture's "points" state loops Sway (2 s) with zero at 0, quarter at 0.25 and one at 1. Its quarter moves to
  // 0.5 in the document, which is handed to the running machine: the quarter is then heard at 1 s, not at 0.5 s, and
  // once a lap.
  const std::string events = "../tests/fixtures/animators/events.json";
  auto heard = std::make_shared<std::vector<float>>();
  engine.onAnimationEvent([heard](const GameEntity &, const AnimationEvent &event) {
    if (event.name == "quarter" && event.phase == AnimationEvent::Phase::Fire)
      heard->push_back(0.0f);
  });
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  GameEntity entity = engine.create("Tentacle", Desc("models/tentacle/tentacle.glb"));
  entity.setAnimator(events);

  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(events), events, error));
  int index = -1;
  for (size_t i = 0; i < doc.state("base", "points")->value("events", nlohmann::json::array()).size(); ++i)
    if ((*doc.state("base", "points"))["events"][i].value("name", std::string()) == "quarter")
      index = static_cast<int>(i);
  CHECK(index >= 0);
  CHECK(doc.setEventAt("base", "points", index, 0.5f, error));
  CHECK(animation.replaceGraph(events, nlohmann::json::parse(doc.document().dump())));
  entity.trigger("points");

  steps.seconds(0.7f, [heard]() { CHECK(heard->empty()); });              // not at 0.5 s any more
  steps.seconds(0.6f, [heard]() { CHECK_EQ(heard->size(), size_t(1)); }); // at 1.0 s
}

TEST_CASE(animator_window_opens_with_a_selected_state_and_its_timeline_draws_without_error) {
  // Opened with "walk" selected, the window (timeline included) is drawn; closed, it contributes nothing. The vertex
  // counts here only show the window is drawn: the timeline's own strokes are not measured (the harness lays the body
  // out small).
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  auto closed = std::make_shared<int>(0);
  editor.openAnimator(kMachine, -1);
  steps.step(3, [&editor]() {
    CHECK(editor.animatorShown());
    ImGui::SetWindowFocus("Animator");
  });
  steps.step(2, [&editor]() {
    editor.animatorView().selection = AnimatorView::Selection::State;
    editor.animatorView().name = "walk";
  });
  steps.step(3, [&editor, closed]() {
    CHECK(editor.animatorShown());
    CHECK(editor.animatorView().timelineOpen);
    CHECK(drawnVertices() > 0);
    *closed = drawnVertices();
    editor.toggleAnimator();
  });
  steps.step(3, [&editor, closed]() {
    CHECK(!editor.animatorShown());
    CHECK(drawnVertices() < *closed);
  });
}

// The plane of a blend by two parameters: drawn by the state's fields, by itself and with a machine that plays it, and
// looking changes nothing
TEST_CASE(animator_plane_of_a_blend_draws_without_an_edit) {
  const std::string file = "games/knight/animators/knight.json";
  GameEntity knight = engine.create("Knight", Desc("models/knight/knight.glb"));
  knight.setAnimator(file);
  knight.setParam("side", 1.2f);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.setWindowSize(1500, 1000);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  for (const Entity id : {static_cast<Entity>(-1), knight.id()}) {
    steps.step(4, [&editor, file, id] {
      editor.openAnimator(file, id);
      AnimatorView &view = editor.animatorView();
      view.selection = AnimatorView::Selection::State;
      view.name = "locomotion";
      view.layer = "base";
    });
    steps.step(6, [&editor] {
      CHECK_EQ(editor.animatorView().name, std::string("locomotion"));
      CHECK(!editor.animatorDocument().dirty());
      CHECK(testing::widgets::window("animator-inspector")->ContentSize.y > 240.0f); // the plane is in it
    });
  }
}

TEST_CASE(animator_selecting_a_state_with_unsorted_events_does_not_edit_it) {
  // A hand-written file lists its events out of order: showing the state (inspector and timeline) only reads them; the
  // list is put in order by the next edit, not by looking at it
  const std::string file = "../tests/fixtures/animators/unsorted_events.json";
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.openAnimator(file, -1);
  steps.step(3, [&editor]() {
    CHECK(editor.animatorShown());
    ImGui::SetWindowFocus("Animator");
    editor.animatorView().selection = AnimatorView::Selection::State;
    editor.animatorView().name = "walk";
  });
  auto revision = std::make_shared<unsigned>(0);
  steps.step(1, [&editor, revision]() { *revision = editor.animatorDocument().revision(); });
  steps.step(5, [&editor, revision]() {
    CHECK(!editor.animatorDocument().dirty());
    CHECK_EQ(editor.animatorDocument().revision(), *revision);
    CHECK_EQ(editor.animatorDocument().document()["states"][0]["events"][0].value("name", std::string()),
             std::string("late"));
  });
}

namespace {
// How far apart two sets of joint matrices are (the largest difference of any element)
float poseDifference(const std::vector<glm::mat4> &a, const std::vector<glm::mat4> &b) {
  float most = a.size() == b.size() ? 0.0f : 1e9f;
  for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    for (int c = 0; c < 4; ++c)
      most = std::max(most, glm::length(a[i][c] - b[i][c]));
  return most;
}
} // namespace

TEST_CASE(animator_preview_pose_shows_a_clip_for_one_update_and_leaves_the_animator_alone) {
  // The tentacle plays Sway, paused (so its pose stands still). A preview of Twist at 0.5 s shows for the update it was
  // asked for; the next one is Sway's pose again, and the Animator still says Sway where it was.
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.play("Sway", 0.0f);
  auto still = std::make_shared<std::vector<glm::mat4>>();
  steps.step(10, [&engine]() { engine.time().setPaused(true); });
  steps.step(2, [&animation, entity, still]() {
    *still = *animation.getJointMatrices(entity.id());
    animation.setPreviewPose(entity.id(), "Twist", 0.5f);
  });
  steps.step(1, [&engine, &animation, entity, still]() {
    CHECK(poseDifference(*animation.getJointMatrices(entity.id()), *still) > 0.01f); // Twist shows
    CHECK_EQ(engine.get<Animator>(entity.id()).clip, std::string("Sway"));
  });
  steps.step(1, [&animation, entity, still]() {
    CHECK(poseDifference(*animation.getJointMatrices(entity.id()), *still) < 1e-4f); // back to Sway, as it stood
  });
}

// --- The sidebars: edits that move the document in memory while its fields are being drawn (these fail under the
// address sanitizer when a field reads what was there before)

TEST_CASE(animator_sidebar_edits_are_followed_by_the_fields_drawn_after_them) {
  using testing::widgets::press;
  auto folder = std::make_shared<Folder>();
  const std::string file = folder->write("sidebars.json", R"({"params":{"pace":{"type":"float","default":0.5}},
    "states":[{"name":"idle","clip":"Sway"},{"name":"walk","clip":"Twist"}],
    "layers":[{"name":"upper","weight":"pace","states":[{"name":"rest"}]}]})");
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.setWindowSize(1500, 1000);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.openAnimator(file, -1);
  auto select = [&editor](AnimatorView::Selection kind, const char *name, const char *layer) {
    AnimatorView &view = editor.animatorView();
    view.selection = kind;
    view.name = name;
    view.layer = layer;
  };

  // A parameter renamed by typing
  steps.step(4, [=] { select(AnimatorView::Selection::Param, "pace", "base"); });
  steps.step(2, [] { press("animator-params", {std::string("Name##param")}); });
  steps.step(2, [] { ImGui::GetIO().AddInputCharactersUTF8("rate"); });
  steps.step(2, [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); });
  steps.step(1, [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false); });
  steps.step(3, [&editor, folder] {
    const auto &document = editor.animatorDocument().document();
    CHECK(!document["params"].contains("pace"));
    CHECK_EQ(document["params"].size(), size_t(1));
    CHECK(document["params"].contains(editor.animatorView().name)); // the renamed one stays selected
    CHECK_EQ(document["layers"][0].value("weight", std::string()), editor.animatorView().name);
  });

  // The first default state of a file that names none
  steps.step(0, [=] { select(AnimatorView::Selection::State, "walk", "base"); });
  steps.step(3, [] { press("animator-inspector", {std::string("Default state##state")}); });
  steps.step(3, [&editor] {
    CHECK_EQ(editor.animatorDocument().document().value("default", std::string()), std::string("walk"));
  });

  // A layer's weight, from a parameter to a number and back
  steps.step(0, [=] { select(AnimatorView::Selection::None, "", "upper"); });
  steps.step(3, [] { press("animator-inspector", {std::string("Weight number##layer")}); });
  steps.step(3, [&editor] {
    const auto &weight = editor.animatorDocument().document()["layers"][0]["weight"];
    CHECK(weight.is_number() && weight.get<float>() == 1.0f);
    press("animator-inspector", {std::string("Weight param##layer")});
  });
  steps.step(3, [&editor] { CHECK(editor.animatorDocument().document()["layers"][0]["weight"].is_string()); });
}
