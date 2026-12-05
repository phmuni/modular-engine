// The Animator window's behaviour around its document: undo and redo of an animator step (through AssetHistory, the
// way the editor applies it), the live reload into a running machine (a state added and reached, the current state
// kept), and the window itself opening on the knight's file and drawing. The document's own rules are in
// animatorDocumentTests.cpp. Nothing here writes into assets/ or tests/fixtures.

#include "components/animationStateMachine.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "systems/animationSystem.h"
#include "systems/editor/animatorDocument.h"
#include "systems/editor/assetHistory.h"
#include "systems/editorUISystem.h"
#include "components/transform.h"
#include "systems/stateSystem.h"
#include "foundation/core/config.h"
#include "testing.h"
#include <imgui/imgui.h>
#include "foundation/core/config.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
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

  // An edit made in the window: a parameter, a state playing another clip, and a transition that waits for the parameter
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(EngineConfig::resolveAsset(kMachine), kMachine, error));
  CHECK(doc.addParam("go", "bool", error));
  CHECK(doc.addState("base", "spin", "Twist", 300.0f, 0.0f, error));
  CHECK(doc.addTransition("base", "any", "spin", error));
  doc.transitionsOf("base").back()["when"] = nlohmann::ordered_json::array({nlohmann::ordered_json{{"param", "go"}, {"op", "true"}}});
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
  doc.transitionsOf("base").back()["when"] = nlohmann::ordered_json::array({nlohmann::ordered_json{{"param", "missing"}}});
  CHECK(!doc.validate().empty()); // the parser names the unknown parameter
  auto &animation = engine.getSystemManager().getSystem<AnimationSystem>();
  CHECK(!animation.replaceGraph(kMachine, nlohmann::json::parse(doc.document().dump())));
}

TEST_CASE(animator_window_opens_on_the_knight_and_draws) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true); // the editor draws (as the other editor tests)
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.openAnimator("animators/knight.json", -1);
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
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / ("animator-window-" + std::to_string(ticks) + "-" + std::to_string(++counter));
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
  steps.step(2, [&editor]() { ImGui::SetWindowFocus("Animator"); });
  steps.step(2, []() { ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true); });
  steps.step(1, []() { ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false); });
  steps.step(3, [&editor, &engine, id]() {
    CHECK(editor.animatorOwnsKeys());
    CHECK(editor.animatorView().selection == AnimatorView::Selection::None); // the state went
    CHECK(engine.has<Transform>(id));                                       // the entity did not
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
