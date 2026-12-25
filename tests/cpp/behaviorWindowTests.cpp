// The editor's Behavior Tree window (editor/behaviorWindow.h): nodes selected and dragged on the canvas, undo, saving,
// edits that run at once, and the character it shows while the game plays

#include "components/behavior.h"
#include "editor/editorUISystem.h"
#include "editorMouse.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/jsonFile.h"
#include "systems/ai/behaviorSystem.h"
#include "systems/app/stateSystem.h"
#include "testing.h"
#include <filesystem>
#include <memory>

using testing::mouse::mouseEvent;

namespace {
const char *const kTree = R"({"format": "keep-behavior", "root": {"type": "selector", "children": [
  {"type": "sequence", "children": [{"type": "check", "key": "angry"}, {"type": "wait", "seconds": 60}]},
  {"type": "set", "key": "calm", "value": 1},
  {"type": "wait", "seconds": 2}]}})";

EditorUISystem &editorOf(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }
BehaviorWindow &windowOf(Engine &engine) { return editorOf(engine).behaviorWindow(); }
BehaviorDocument &documentOf(Engine &engine) { return windowOf(engine).document(); }

std::string openTree(Engine &engine, testing::Steps &steps, const char *name) {
  const std::string path = testing::tempDir(name) + "/a.behavior.json";
  CHECK(JsonFile::writeText(path, kTree));
  engine.setWindowSize(1500, 1000);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(2, [&engine, path] { editorOf(engine).openBehavior(engine, path); });
  steps.step(6, [&engine, path] {
    CHECK(windowOf(engine).shown());
    CHECK_EQ(documentOf(engine).asset(), path);
    CHECK_EQ(documentOf(engine).nodes().size(), size_t(6));
  });
  return path;
}

std::string typeOf(Engine &engine, int node) {
  const BehaviorDocument &document = documentOf(engine);
  return document.has(node) ? document.nodes()[static_cast<size_t>(node)].type->id : "";
}
} // namespace

TEST_CASE(behavior_window_selects_and_drags_nodes_input) {
  openTree(engine, steps, "behavior_window");
  Engine *game = &engine;
  const auto at = [game](int node, float down = 0.0f) {
    return windowOf(*game).onScreen(node) + glm::vec2(0.0f, down);
  };
  const auto click = [&](std::function<glm::vec2()> where) {
    steps.step(3, [=] { mouseEvent(where(), SDL_EVENT_MOUSE_MOTION); });
    steps.step(3, [=] { mouseEvent(where(), SDL_EVENT_MOUSE_BUTTON_DOWN); });
    steps.step(3, [=] { mouseEvent(where(), SDL_EVENT_MOUSE_BUTTON_UP); });
  };
  click([=] { return at(4); });
  steps.step(3, [=] {
    CHECK_EQ(documentOf(*game).selected(), 4);
    CHECK(!documentOf(*game).dirty());
    CHECK(windowOf(*game).ownsKeys());
  });
  // The last node into the sequence: onto its middle
  steps.step(3, [=] { mouseEvent(at(5), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [=] { mouseEvent(at(5), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [=] { mouseEvent(glm::mix(at(5), at(1), 0.5f), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [=] { mouseEvent(at(1), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [=] { mouseEvent(at(1), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(4, [=] {
    CHECK_EQ(documentOf(*game).nodes()[1].children.size(), size_t(3));
    CHECK_EQ(documentOf(*game).selected(), 4);
    CHECK_EQ(typeOf(*game, 4), std::string("wait"));
    CHECK(documentOf(*game).dirty());
    CHECK_EQ(editorOf(*game).unsavedChanges(*game).size(), size_t(1));
    editorOf(*game).undoOrRedo(*game, false); // one step
  });
  steps.step(3, [=] {
    CHECK(!documentOf(*game).dirty());
    editorOf(*game).undoOrRedo(*game, true);
  });
  steps.step(3, [=] { CHECK_EQ(documentOf(*game).nodes()[1].children.size(), size_t(3)); });
  // An undo in the middle of a drag: the number of what was held is of no node, or of another
  steps.step(1, [=] { CHECK(documentOf(*game).add(0, -1, "wait")); });
  steps.step(3, [=] { mouseEvent(at(6), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [=] { mouseEvent(at(6), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [=] { mouseEvent(at(1), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [=] { editorOf(*game).undoOrRedo(*game, false); });
  steps.step(3, [=] { mouseEvent(at(1), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [=] { CHECK_EQ(documentOf(*game).nodes().size(), size_t(6)); });
  // The + of the root opens the menu that adds
  click([=] { return windowOf(*game).plusOnScreen(0); });
  steps.step(3, [=] {
    CHECK_EQ(documentOf(*game).selected(), 0);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
  });
}

TEST_CASE(behavior_window_edits_run_at_once_and_closing_takes_them_back_input) {
  const std::string path = openTree(engine, steps, "behavior_window_live");
  Engine *game = &engine;
  EntityDesc desc;
  desc.behavior = path;
  const GameEntity guard = engine.create("Guard", desc);
  const auto calm = [guard] { return guard.memory("calm"); };
  steps.step(6, [=] {
    CHECK(calm() == BehaviorValue(1.0f));
    CHECK_EQ(windowOf(*game).watched(), guard.id());
    CHECK(documentOf(*game).setField(4, "value", 2));
    CHECK(documentOf(*game).setField(5, "seconds", 0));
  });
  steps.step(4, [=] {
    CHECK(calm() == BehaviorValue(2.0f)); // not saved, and it runs
    documentOf(*game).setField(4, "key", "");
  });
  steps.step(4, [=] {
    CHECK_EQ(documentOf(*game).problems().size(), size_t(1));
    CHECK(calm() == BehaviorValue(2.0f)); // the last version that had none
    editorOf(*game).closeBehavior(*game);
    CHECK(!windowOf(*game).shown());
  });
  steps.step(4, [=] {
    CHECK(calm() == BehaviorValue(1.0f)); // the file's
    editorOf(*game).openBehavior(*game, path);
  });
  steps.step(4, [=] {
    documentOf(*game).setField(4, "value", 3);
    CHECK(editorOf(*game).saveChanges(*game)); // what Save and quit does
    CHECK(!documentOf(*game).dirty());
    BehaviorDocument again;
    std::string error;
    CHECK(again.open(path, error));
    CHECK_EQ(again.field(4, "value").get<int>(), 3);
  });
}

TEST_CASE(behavior_window_makes_files_and_asks_before_leaving_edits) {
  const std::string folder = testing::tempDir("behavior_window_new");
  const std::string first = BehaviorWindow::createFile(folder), second = BehaviorWindow::createFile(folder);
  CHECK_EQ(std::filesystem::path(first).filename().string(), std::string("New Behavior.behavior.json"));
  CHECK_EQ(std::filesystem::path(second).filename().string(), std::string("New Behavior 2.behavior.json"));
  CHECK(AssetBrowser::classify(first) == AssetBrowser::Kind::Behavior);
  CHECK(AssetBrowser::classify("scenes/guard.behavior.json") == AssetBrowser::Kind::Behavior);
  Engine *game = &engine;
  engine.setWindowSize(1500, 1000);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(2, [=] { editorOf(*game).openBehavior(*game, first); });
  steps.step(3, [=] {
    CHECK(documentOf(*game).problems().empty()); // a new one runs as it is
    documentOf(*game).setField(0, "note", "Guard");
    editorOf(*game).openBehavior(*game, second);
  });
  steps.step(4, [=] {
    CHECK_EQ(documentOf(*game).asset(), first);
    testing::widgets::press("Unsaved behavior tree", {std::string("Don't save")});
  });
  steps.step(5, [=] {
    CHECK_EQ(documentOf(*game).asset(), second);
    CHECK(!documentOf(*game).dirty());
  });
}

TEST_CASE(behavior_window_lists_the_values_of_the_tree) {
  openTree(engine, steps, "behavior_window_values");
  Engine *game = &engine;
  steps.step(1, [=] { CHECK(documentOf(*game).setValue("reach", 4)); });
  steps.step(3, [=] { testing::widgets::press("##behaviorSide", {std::string("reach"), std::string("x")}); });
  steps.step(3, [=] {
    CHECK(documentOf(*game).values().empty()); // its x takes it out
    CHECK(documentOf(*game).setValue("reach", 4));
  });
  steps.step(3, [=] { CHECK_EQ(documentOf(*game).values().size(), size_t(1)); });
}

TEST_CASE(behavior_section_lists_the_values_the_tree_reads) {
  const std::string path = testing::tempDir("behavior_section") + "/a.behavior.json";
  CHECK(JsonFile::writeText(path, R"({"format": "keep-behavior", "values": {"reach": 4}, "root":
    {"type": "sequence", "children": [{"type": "near", "distance": "$reach"}, {"type": "patrol", "points": "$round"}]}})"));
  Engine *game = &engine;
  engine.setWindowSize(1500, 1000);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  GameEntity guard = engine.create("Guard");
  guard.setBehavior(path);
  CHECK_EQ(guard.behavior(), path);
  engine.tryGet<Behavior>(guard.id())->values["round"] = std::string("A");
  const auto tree = engine.getSystemManager().getSystem<BehaviorSystem>().tree(path);
  CHECK(tree != nullptr);
  CHECK(tree && tree->references().size() == 2 && tree->references()[0].second == BehaviorValue(4.0f));
  CHECK(guard.memory("reach") == BehaviorValue(4.0f)); // the tree's
  steps.step(3, [=] { editorOf(*game).selectedEntity = guard.id(); });
  steps.step(6, [=] {
    ImGuiWindow *panel = testing::widgets::window("PropertiesScroll");
    CHECK(panel && panel->ContentSize.y > 100.0f);
  });
}

TEST_CASE(behavior_window_keeps_the_active_node_in_sight_until_the_canvas_is_moved_input) {
  const std::string path = testing::tempDir("behavior_window_follow") + "/a.behavior.json";
  nlohmann::json children = nlohmann::json::array();
  for (int i = 0; i < 40; ++i)
    children.push_back({{"type", "set"}, {"key", "step"}, {"value", i}});
  children.push_back({{"type", "wait"}, {"seconds", 60}});
  const nlohmann::json tree = {{"format", "keep-behavior"}, {"root", {{"type", "sequence"}, {"children", children}}}};
  CHECK(JsonFile::writeText(path, tree.dump()));
  Engine *game = &engine;
  engine.setWindowSize(1500, 1000);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  EntityDesc desc;
  desc.behavior = path;
  engine.create("Guard", desc);
  const auto inSight = [game](int node) {
    const ImGuiWindow *window = testing::widgets::window("Behavior Tree");
    const glm::vec2 at = windowOf(*game).onScreen(node);
    return window && window->InnerRect.Contains(ImVec2(at.x, at.y));
  };
  steps.step(2, [=] { editorOf(*game).openBehavior(*game, path); });
  steps.step(6, [=] {
    CHECK(inSight(41));
    CHECK(!inSight(0));
    mouseEvent(windowOf(*game).onScreen(41), SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(3, [=] { mouseEvent(windowOf(*game).onScreen(41), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(3, [=] { mouseEvent(windowOf(*game).onScreen(41), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [=] { testing::widgets::press("Behavior Tree", {std::string("Fit")}); });
  steps.step(4, [=] { CHECK(inSight(0)); });
}
