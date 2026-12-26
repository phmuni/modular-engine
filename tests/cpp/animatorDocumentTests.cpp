// The Animator window's document (editor/animatorDocument.h): edits of a state machine file in place, the
// names that follow a rename, the refusals, the node positions under "editor", the save layout, and the knight's file
// saved and read back by the real parser.

#include "describe.h"
#include "editor/animatorDocument.h"
#include "foundation/config.h"
#include "systems/animation/animationGraph.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>

namespace {
// The knight's file as the engine finds it (the engine's assets folder, whatever the test runs from)
std::string knightFile() { return EngineConfig::resolveAsset("games/knight/animators/knight.json"); }

// A small machine with a layer, a blend, and keys the editor does not know
const char *kMachine = R"({
  "note": "kept",
  "default": "idle",
  "params": { "speed": { "type": "float" }, "dead": "bool", "hit": "trigger" },
  "states": [
    { "name": "idle", "clip": "Idle" },
    { "name": "walk", "blend": { "param": "speed", "clips": [ { "clip": "Walk", "at": 0 } ] } },
    { "name": "die", "clip": "Death", "loop": false }
  ],
  "transitions": [
    { "from": "idle", "to": "walk", "when": [ { "param": "speed", "op": ">", "value": 0.1 } ] },
    { "from": "any", "to": "die", "when": [ { "param": "dead" } ] },
    { "from": "idle", "to": "die", "when": [ { "param": "hit", "op": "trigger" } ] }
  ],
  "layers": [
    { "name": "upper", "mask": { "spine": 0.5 }, "weight": "speed", "states": [ { "name": "empty" }, { "name": "aim", "clip": "Aim" } ],
      "transitions": [ { "from": "empty", "to": "aim", "when": [ { "param": "hit", "op": "trigger" } ] } ] }
  ]
})";

// A temporary directory of this run, removed when the test ends
struct TempDir {
  std::filesystem::path path;
  TempDir() {
    // Tests run in parallel processes: the name is unique by the clock and a counter, not by rand()
    static int counter = 0;
    const auto ticks = std::random_device{}(); // tests run at the same time: a clock could give two the same
    path = std::filesystem::temp_directory_path() /
           ("animator-doc-" + std::to_string(ticks) + "-" + std::to_string(++counter));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code error;
    std::filesystem::remove_all(path, error);
  }
  std::string file(const std::string &name, const std::string &text) const {
    const std::string where = (path / name).string();
    std::ofstream out(where);
    out << text;
    return where;
  }
};

std::string readAll(const std::string &file) {
  std::ifstream in(file);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return text;
}

bool openFile(AnimatorDocument &doc, const std::string &file) {
  std::string error;
  return doc.open(file, "animators/test.json", error);
}

std::string transitionsSummary(const nlohmann::json &list) {
  std::string text;
  for (const nlohmann::json &t : list)
    text += t.value("from", std::string()) + ">" + t.value("to", std::string()) + ";";
  return text;
}
} // namespace

// The Animator is opened by a click on the file: an exception there ended the game
TEST_CASE(animator_file_with_values_of_the_wrong_type_is_refused_with_the_reason) {
  TempDir dir;
  for (const char *text : {R"({"states": [{"name": {}}]})", R"({"states": [{"name": "a"}, {"name": 5}]})",
                           R"({"layers": [{"name": []}]})", R"({"states": 5, "transitions": {"a": 1}, "layers": 3})"}) {
    AnimatorDocument doc;
    std::string error;
    if (!doc.open(dir.file("wrong.json", text), "animators/wrong.json", error)) {
      CHECK(!doc.isOpen());
      CHECK(error.find("wrong.json") != std::string::npos);
    }
  }
  AnimatorDocument doc;
  CHECK(!openFile(doc, dir.file("name.json", R"({"states": [{"name": {}}]})")));
  CHECK(openFile(doc, dir.file("good.json", R"({"states": [{"name": "a", "clip": "Sway"}]})")));
}

TEST_CASE(animator_rename_state_updates_transitions_and_default) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(doc.renameState("base", "idle", "stand", error));
  CHECK_EQ(doc.defaultOf("base"), std::string("stand"));
  CHECK_EQ(transitionsSummary(doc.transitionsOf("base")), std::string("stand>walk;any>die;stand>die;"));
  CHECK(doc.dirty());
  // A name in use is refused and changes nothing
  CHECK(!doc.renameState("base", "stand", "walk", error));
  CHECK(!error.empty());
  CHECK_EQ(doc.defaultOf("base"), std::string("stand"));
}

TEST_CASE(animator_delete_state_removes_its_transitions) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(doc.deleteState("base", "walk", error));
  CHECK_EQ(transitionsSummary(doc.transitionsOf("base")), std::string("any>die;idle>die;"));
  CHECK_EQ(doc.statesOf("base").size(), size_t(2));
  CHECK(doc.validate().empty());
  // The default moves to a state that exists when the default is deleted
  CHECK(doc.deleteState("base", "idle", error));
  CHECK_EQ(doc.defaultOf("base"), std::string("die"));
  // The last state of a layer or the file cannot go
  CHECK(doc.deleteState("upper", "empty", error));
  CHECK(!doc.deleteState("upper", "aim", error));
  CHECK_EQ(doc.statesOf("upper").size(), size_t(1));
}

TEST_CASE(animator_param_rename_updates_conditions_and_blend) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(doc.renameParam("speed", "pace", error));
  const nlohmann::ordered_json first = doc.transitionsOf("base")[0];
  CHECK_EQ(first["when"][0]["param"].get<std::string>(), std::string("pace"));
  CHECK_EQ(doc.statesOf("base")[1]["blend"]["param"].get<std::string>(), std::string("pace"));
  CHECK(doc.document()["params"].contains("pace"));
  CHECK(!doc.document()["params"].contains("speed"));
  // (the layer's weight follows a rename too; the upper layer uses "speed" as its weight, see kMachine)
  CHECK(!doc.renameParam("speed", "pace", error)); // the old name is gone
}

TEST_CASE(animator_param_that_is_a_states_time_is_followed_and_held) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", R"({"params": {"height": "float"},
    "states": [{"name": "climb", "clip": "Climb", "time": "height"}]})")));
  std::string error;
  CHECK(!doc.deleteParam("height", error));
  CHECK(error.find("time of state") != std::string::npos);
  CHECK(doc.renameParam("height", "rungs", error));
  CHECK_EQ(doc.statesOf("base")[0]["time"].get<std::string>(), std::string("rungs"));
}

// A blend by two parameters: either is followed by a rename and holds back a delete, and the clips keep their places
TEST_CASE(animator_blend_by_two_parameters_is_edited) {
  (void)engine;
  AnimatorDocument doc;
  std::string error;
  const std::string file = testing::tempDir("blend2d_document") + "/moves.json";
  std::ofstream(file) << R"({"params": {"side": "float", "ahead": "float"}, "states": [{"name": "move", "blend": {
    "param": "side", "clips": [{"clip": "a", "at": -1}, {"clip": "b", "at": 2}]}}]})";
  CHECK(doc.open(file, file, error));
  auto &blend = (*doc.state("base", "move"))["blend"];
  AnimatorDocument::setBlendParams(blend, "side", "ahead");
  CHECK(AnimatorDocument::blendParams(blend) == (std::vector<std::string>{"side", "ahead"}));
  CHECK(AnimatorDocument::blendPlace(blend["clips"][1]) == glm::vec2(2.0f, 0.0f));
  AnimatorDocument::setBlendPlace(blend["clips"][1], {2.0f, 3.0f}, true);
  CHECK_EQ(doc.validate(), std::string());
  CHECK(doc.renameParam("ahead", "forward", error));
  CHECK_EQ(blend["param"].dump(), std::string(R"(["side","forward"])"));
  AnimatorDocument::setBlendPlace(blend["clips"][1], {2.4f, -0.1f}, true); // written as short as it reads
  CHECK_EQ(blend["clips"][1]["at"].dump(), std::string("[2.4,-0.1]"));
  blend["clips"][1]["at"] = {2.4, 0.123456789};
  CHECK(doc.renameParam("forward", "ahead", error)); // a rename leaves the places as they were written
  CHECK_EQ(blend["clips"][1]["at"].dump(), std::string("[2.4,0.123456789]"));
  CHECK(doc.renameParam("ahead", "forward", error));
  AnimatorDocument::setBlendPlace(blend["clips"][1], {2.0f, 3.0f}, true);
  CHECK(!doc.deleteParam("forward", error));
  CHECK(!doc.setParamType("forward", "bool", error));
  CHECK_EQ(doc.validate(), std::string());
  AnimatorDocument::setBlendParams(blend, "side", ""); // back to one: along x
  CHECK_EQ(blend["param"].dump(), std::string(R"("side")"));
  CHECK_EQ(AnimatorDocument::blendPlace(blend["clips"][1]).x, 2.0f);
  CHECK(blend["clips"][1]["at"].is_number());
  CHECK_EQ(doc.validate(), std::string());
  CHECK(doc.deleteParam("forward", error));
}

TEST_CASE(animator_param_delete_is_refused_while_used) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(!doc.deleteParam("speed", error));
  CHECK(error.find("speed") != std::string::npos);
  CHECK(doc.document()["params"].contains("speed"));
  CHECK(doc.deleteParam("dead", error) == false); // used by the "any" transition
  CHECK(doc.addParam("unused", "bool", error));
  CHECK(doc.deleteParam("unused", error));
}

TEST_CASE(animator_unknown_keys_survive_an_edit_and_a_save) {
  TempDir dir;
  const std::string file = dir.file("m.json", kMachine);
  AnimatorDocument doc;
  CHECK(openFile(doc, file));
  std::string error;
  CHECK(doc.addState("base", "run", "Run", 10.0f, 20.0f, error));
  CHECK(doc.save(error));
  CHECK(!doc.dirty());
  const std::string text = readAll(file);
  CHECK(text.find("\"note\": \"kept\"") != std::string::npos);
  CHECK(text.find("\"loop\": false") != std::string::npos);
  AnimatorDocument again;
  CHECK(openFile(again, file));
  CHECK_EQ(again.document()["note"].get<std::string>(), std::string("kept"));
  CHECK(again.state("base", "run") != nullptr);
}

TEST_CASE(animator_node_positions_are_written_and_read_back) {
  TempDir dir;
  const std::string file = dir.file("m.json", kMachine);
  AnimatorDocument doc;
  CHECK(openFile(doc, file));
  std::string error;
  doc.setPosition("base", "walk", 333.5f, -12.25f);
  doc.setPosition("upper", "aim", 7.0f, 8.0f);
  CHECK(doc.save(error));
  const std::string text = readAll(file);
  CHECK(text.find("\"editor\"") != std::string::npos);
  AnimatorDocument again;
  CHECK(openFile(again, file));
  float x = 0.0f, y = 0.0f;
  CHECK(again.position("base", "walk", x, y));
  CHECK_NEAR(x, 333.5f, 1e-3f);
  CHECK_NEAR(y, -12.3f, 1e-3f); // written to a tenth of a pixel
  CHECK(again.position("upper", "aim", x, y));
  CHECK_NEAR(x, 7.0f, 1e-3f);
}

TEST_CASE(animator_automatic_layout_gives_each_state_its_own_place) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine))); // no "editor" key: every state is laid out on open
  std::set<std::pair<float, float>> places;
  for (const char *name : {"idle", "walk", "die"}) {
    float x = 0.0f, y = 0.0f;
    CHECK(doc.position("base", name, x, y));
    places.insert({x, y});
  }
  CHECK_EQ(places.size(), size_t(3));
  float x = 0.0f, y = 0.0f;
  CHECK(doc.position("base", "idle", x, y));
  CHECK_NEAR(x, 40.0f, 1e-3f); // the default state is the first column
  CHECK(doc.position("base", "walk", x, y));
  CHECK(x > 40.0f); // and the states it leads to are to its right
}

TEST_CASE(animator_compact_layout_puts_small_objects_on_one_line) {
  const std::string small = AnimatorDocument::format(nlohmann::ordered_json::parse(R"({"clip": "Idle", "at": 0.5})"));
  CHECK_EQ(small, std::string("{ \"clip\": \"Idle\", \"at\": 0.5 }\n"));
  const std::string list = AnimatorDocument::format(nlohmann::ordered_json::parse(R"({"clips": [1, 2, 3]})"));
  CHECK_EQ(list, std::string("{ \"clips\": [1, 2, 3] }\n"));
  // Floats are written exactly (the shortest text that reads back as the same value)
  const std::string rounded = AnimatorDocument::format(nlohmann::ordered_json::parse(R"({"fade": 0.123456})"));
  CHECK_EQ(rounded, std::string("{ \"fade\": 0.123456 }\n")); // numbers are not rounded
  // A state too long for one line is expanded, its members a line each
  const std::string big = AnimatorDocument::format(nlohmann::ordered_json::parse(
      R"({"states": [{"name": "a_long_state_name_here", "clip": "A_Very_Long_Clip_Name_For_The_Test", "speed": 1.25, "loop": true, "footIK": false, "events": [{"name": "step", "at": 0.25}]}]})"));
  CHECK(big.find("\n      \"name\": \"a_long_state_name_here\",\n") != std::string::npos);
  CHECK(big.find("\"events\": [{ \"name\": \"step\", \"at\": 0.25 }]") != std::string::npos);
}

TEST_CASE(animator_saved_knight_parses_to_an_equivalent_graph) {
  AnimatorDocument doc;
  std::string error;
  CHECK(doc.open(knightFile(), "games/knight/animators/knight.json", error));
  CHECK(doc.validate().empty());
  doc.setPosition("base", "locomotion", 5.0f, 6.0f);
  // The text a save writes, read back by the real parser (a file copy would only repeat this)
  const std::string text = AnimatorDocument::format(doc.document());
  const nlohmann::json written = nlohmann::json::parse(text);

  AnimationGraph original, reread;
  std::string reason;
  CHECK(AnimationGraph::parse(nlohmann::json::parse(doc.document().dump()), original, reason));
  CHECK(AnimationGraph::parse(written, reread, reason));
  CHECK_EQ(reread.base.states.size(), original.base.states.size());
  CHECK_EQ(reread.base.transitions.size(), original.base.transitions.size());
  CHECK_EQ(reread.params.size(), original.params.size());
  CHECK_EQ(reread.layers.size(), original.layers.size());
  CHECK_EQ(reread.base.defaultState, original.base.defaultState);
  for (size_t i = 0; i < original.base.states.size(); ++i)
    CHECK_EQ(reread.base.states[i].name, original.base.states[i].name);
}

TEST_CASE(animator_moving_a_transition_reorders_among_its_source) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  int moved = -1;
  // idle has two transitions (index 0 and 2): the one at 2 moves up over nothing else from idle
  CHECK(doc.moveTransition("base", 2, -1, &moved));
  CHECK_EQ(moved, 0);
  CHECK_EQ(transitionsSummary(doc.transitionsOf("base")), std::string("idle>die;any>die;idle>walk;"));
  CHECK(!doc.moveTransition("base", 0, -1, &moved)); // nothing from idle above it
}

TEST_CASE(animator_refused_edits_change_nothing) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  const nlohmann::ordered_json before = doc.document();
  CHECK(!doc.addState("base", "idle", "Idle", 0.0f, 0.0f, error));     // the name is taken
  CHECK(!doc.addState("base", "fresh", "", 0.0f, 0.0f, error));        // the base needs a clip
  CHECK(!doc.addBlendState("base", "mix", "dead", 0.0f, 0.0f, error)); // a blend needs a float
  CHECK(!doc.addTransition("base", "idle", "nowhere", error));
  CHECK(doc.document() == before);
}

TEST_CASE(animator_restore_puts_back_a_document_and_its_dirty_flag) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  const nlohmann::ordered_json original = doc.document();
  std::string error;
  CHECK(doc.renameState("base", "die", "dead_end", error));
  CHECK(doc.dirty());
  doc.restore(original);
  CHECK(doc.document() == original);
  CHECK(!doc.dirty());
}

TEST_CASE(animator_rename_and_delete_inside_a_layer_update_its_default_and_transitions) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(doc.setDefault("upper", "aim", error));
  CHECK(doc.addTransition("upper", "any", "aim", error));
  CHECK(doc.renameState("upper", "aim", "aim2", error));
  CHECK_EQ(doc.defaultOf("upper"), std::string("aim2"));
  CHECK_EQ(transitionsSummary(doc.transitionsOf("upper")), std::string("empty>aim2;any>aim2;"));
  CHECK(doc.deleteState("upper", "aim2", error));
  CHECK_EQ(transitionsSummary(doc.transitionsOf("upper")), std::string(""));
  CHECK_EQ(doc.defaultOf("upper"), std::string("empty")); // the default moves to a state that exists
  CHECK(doc.validate().empty());
}

TEST_CASE(animator_renaming_a_weight_param_updates_the_layer_and_its_delete_is_refused) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(doc.renameParam("speed", "pace", error)); // the upper layer's weight is "speed"
  CHECK_EQ(doc.layer("upper")->value("weight", std::string()), std::string("pace"));
  CHECK(doc.addParam("w", "float", error));
  (*doc.layer("upper"))["weight"] = "w";
  doc.touch();
  CHECK(!doc.deleteParam("w", error));
  CHECK(error.find("weight") != std::string::npos);
  // A parameter a blend or a weight reads stays a float
  CHECK(!doc.setParamType("pace", "bool", error));
  CHECK(doc.setParamType("hit", "float", error)); // the trigger is only in conditions: it may change
}

TEST_CASE(animator_rename_and_delete_layer_move_their_positions) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  doc.setPosition("upper", "aim", 70.0f, 80.0f);
  CHECK(doc.renameLayer("upper", "top", error));
  float x = 0.0f, y = 0.0f;
  CHECK(doc.position("top", "aim", x, y));
  CHECK_NEAR(x, 70.0f, 1e-3f);
  CHECK(!doc.position("upper", "aim", x, y));
  CHECK(doc.deleteLayer("top", error));
  CHECK(!doc.position("top", "aim", x, y));
}

TEST_CASE(animator_saves_floats_exactly) {
  TempDir dir;
  const std::string file = dir.file("f.json", R"({
  "params": { "speed": { "type": "float", "default": 0.00001 } },
  "states": [ { "name": "idle", "clip": "Idle" } ],
  "transitions": [ { "from": "idle", "to": "idle", "fade": 0.123456, "when": [ { "param": "speed", "op": ">", "value": 0.000003 } ] } ]
})");
  AnimatorDocument doc;
  CHECK(openFile(doc, file));
  std::string error;
  doc.setPosition("base", "idle", 1.0f, 2.0f);
  CHECK(doc.save(error));
  AnimatorDocument again;
  CHECK(openFile(again, file));
  CHECK(again.document()["params"]["speed"]["default"].get<double>() == 0.00001);
  CHECK(again.document()["transitions"][0]["fade"].get<double>() == 0.123456);
  CHECK(again.document()["transitions"][0]["when"][0]["value"].get<double>() == 0.000003);
}

TEST_CASE(animator_position_edits_do_not_change_the_graph_revision) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  const unsigned revision = doc.revision(), graph = doc.graphRevision();
  doc.setPosition("base", "walk", 500.0f, 60.0f);
  CHECK(doc.revision() != revision);
  CHECK(doc.dirty());
  CHECK_EQ(doc.graphRevision(), graph); // a drag of a node never reloads the running machines
  std::string error;
  CHECK(doc.renameState("base", "walk", "stride", error));
  CHECK(doc.graphRevision() != graph);
}

TEST_CASE(animator_dirty_follows_the_saved_file_through_undo_and_redo) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  const nlohmann::ordered_json before = doc.document();
  std::string error;
  CHECK(doc.renameState("base", "walk", "stride", error));
  const nlohmann::ordered_json after = doc.document();
  CHECK(doc.dirty());
  CHECK(doc.save(error));
  CHECK(!doc.dirty());
  doc.restore(before); // the undo of the edit that was saved: not the file any more
  CHECK(doc.dirty());
  doc.restore(after); // the redo: the file again
  CHECK(!doc.dirty());
}

TEST_CASE(animator_two_saves_in_a_row_leave_no_temporary_file) {
  TempDir dir;
  const std::string file = dir.file("m.json", kMachine);
  AnimatorDocument doc;
  CHECK(openFile(doc, file));
  std::string error;
  doc.setPosition("base", "idle", 3.0f, 4.0f);
  CHECK(doc.save(error));
  doc.setPosition("base", "idle", 5.0f, 6.0f);
  CHECK(doc.save(error));
  CHECK(!std::filesystem::exists(file + ".tmp"));
  CHECK(std::filesystem::exists(file));
}

TEST_CASE(animator_any_is_not_a_state_name) {
  TempDir dir;
  AnimatorDocument doc;
  CHECK(openFile(doc, dir.file("m.json", kMachine)));
  std::string error;
  CHECK(!doc.addState("base", "any", "Idle", 0.0f, 0.0f, error));
  CHECK(!doc.renameState("base", "walk", "any", error));
  CHECK(doc.statesOf("base").size() == size_t(3));
}

// --- Animation events: the timeline's operations
// ----------------------------------------------------------------------

namespace {
// Two events in "walk" (a point at 0.5, a window 0.2 to 0.4, given in that order), a state with no clip, a note kept
const char *kEventMachine = R"({
  "note": "kept",
  "default": "walk",
  "params": { "go": "trigger" },
  "states": [
    { "name": "walk", "clip": "Walk", "events": [ { "name": "step", "at": 0.5 }, { "name": "swing", "from": 0.2, "to": 0.4 } ] },
    { "name": "idle", "clip": "Idle" }
  ],
  "transitions": [ { "from": "walk", "to": "idle", "when": [ { "param": "go" } ] } ]
})";

nlohmann::ordered_json eventsOf(AnimatorDocument &doc, const std::string &state) {
  return doc.state("base", state)->value("events", nlohmann::ordered_json::array());
}
} // namespace

TEST_CASE(animator_timeline_snaps_to_frames_and_maps_pixels) {
  // 1.2 s at 30 fps is 36 frames: a snap is 1/36 of the clip
  CHECK_NEAR(animatorTimeline::snapStep(1.2f), 1.0f / 36.0f, 1e-6f);
  CHECK_NEAR(animatorTimeline::snapTime(0.5f, 1.2f, false), 0.5f, 1e-6f);
  CHECK_NEAR(animatorTimeline::snapTime(0.52f, 1.2f, false), 19.0f / 36.0f, 1e-6f); // 18.72 frames: 19
  CHECK_NEAR(animatorTimeline::snapTime(0.51f, 1.2f, false), 18.0f / 36.0f, 1e-6f); // 18.36 frames: 18
  CHECK_NEAR(animatorTimeline::snapTime(0.52f, 1.2f, true), 0.52f, 1e-6f);          // Alt: free
  CHECK_NEAR(animatorTimeline::snapTime(1.4f, 1.2f, false), 1.0f, 1e-6f);           // kept in the clip
  // The length not known (a blend cycle, no model): hundredths
  CHECK_NEAR(animatorTimeline::snapStep(0.0f), 0.01f, 1e-6f);
  CHECK_NEAR(animatorTimeline::snapTime(0.123f, 0.0f, false), 0.12f, 1e-6f);
  CHECK_NEAR(animatorTimeline::snapTime(0.123f, -1.0f, false), 0.12f, 1e-6f);
  CHECK_NEAR(animatorTimeline::snapTime(0.123f, 0.0f, true), 0.123f, 1e-6f);
  // The track: 100 px to 300 px
  CHECK_NEAR(animatorTimeline::timeAt(200.0f, 100.0f, 200.0f), 0.5f, 1e-6f);
  CHECK_NEAR(animatorTimeline::timeAt(50.0f, 100.0f, 200.0f), 0.0f, 1e-6f);
  CHECK_NEAR(animatorTimeline::timeAt(400.0f, 100.0f, 200.0f), 1.0f, 1e-6f);
  CHECK_NEAR(animatorTimeline::xAt(0.25f, 100.0f, 200.0f), 150.0f, 1e-4f);
  CHECK_NEAR(animatorTimeline::xAt(1.5f, 100.0f, 200.0f), 300.0f, 1e-4f);
}

TEST_CASE(animator_event_add_point_and_window_sorted_by_start_with_the_index_followed) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  int index = -1;
  CHECK(doc.addEvent("base", "walk", "land", false, 0.3f, error, &index));
  CHECK_EQ(index, 1); // between the window (0.2) and the point at 0.5
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"land","at":0.3},{"name":"step","at":0.5}])"));
  // A window added at the playhead is a tenth of the clip, kept inside it
  CHECK(doc.addEvent("base", "walk", "dash", true, 0.95f, error, &index));
  CHECK_EQ(index, 3);
  CHECK_EQ(eventsOf(doc, "walk")[3].dump(), std::string(R"({"name":"dash","from":0.9,"to":1.0})"));
  CHECK(doc.document().value("note", std::string()) == std::string("kept")); // keys the editor does not know survive
}

TEST_CASE(animator_event_refusals_change_nothing) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  CHECK(doc.addLayer("upper", error));
  const nlohmann::ordered_json before = doc.document();
  CHECK(!doc.addEvent("upper", "empty", "x", false, 0.5f, error)); // plays nothing: no events
  CHECK(!doc.addEvent("base", "walk", "", false, 0.5f, error));    // a name is needed
  CHECK(!doc.addEvent("base", "nope", "x", false, 0.5f, error));
  CHECK(!doc.setEventAt("base", "walk", 1, 0.6f, error));                  // index 1 is a window
  CHECK(!doc.setEventWindow("base", "walk", 0, 0.1f, 0.2f, 0.01f, error)); // index 0 is a point
  CHECK(!doc.renameEvent("base", "walk", 7, "x", error));                  // no such index
  CHECK(!doc.deleteEvent("base", "walk", -1, error));
  CHECK(!doc.convertEvent("base", "walk", 1, true, error)); // already a window
  CHECK(!doc.renameEvents("base", "walk", "nothing", "x", error));
  CHECK(doc.document() == before);
}

TEST_CASE(animator_event_point_moves_and_resorts_and_the_index_follows_it) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  int moved = -1;
  // step (index 0) moves to 0.3: it now comes after the window's start, so it is index 1
  CHECK(doc.setEventAt("base", "walk", 0, 0.3f, error, &moved));
  CHECK_EQ(moved, 1);
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"step","at":0.3}])"));
  // Values are kept in 0..1 and written short
  CHECK(doc.setEventAt("base", "walk", 1, 1.7f, error, &moved));
  CHECK_EQ(moved, 1);
  CHECK_EQ(eventsOf(doc, "walk")[1].dump(), std::string(R"({"name":"step","at":1.0})"));
}

TEST_CASE(animator_event_window_edges_clamp_to_the_clip_and_keep_a_minimum_width) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  int moved = -1;
  // The file lists the point first and the window second: the window (its start is 0.2) sorts to index 0
  CHECK(doc.setEventWindow("base", "walk", 1, 0.2f, 0.9f, 1.0f / 36.0f, error, &moved));
  CHECK_EQ(moved, 0);
  CHECK_EQ(eventsOf(doc, "walk")[0].dump(), std::string(R"({"name":"swing","from":0.2,"to":0.9})"));
  // A start dragged past its end stops a width short of it (the end is kept)
  CHECK(doc.setEventWindow("base", "walk", 0, 0.95f, 0.5f, 0.05f, error, &moved));
  CHECK_EQ(moved, 0); // from 0.45 still sorts before the point at 0.5
  CHECK_EQ(eventsOf(doc, "walk")[0].dump(), std::string(R"({"name":"swing","from":0.45,"to":0.5})"));
  // An end dragged below zero stops at the minimum width from the start, which is pushed into the clip
  CHECK(doc.setEventWindow("base", "walk", 0, -1.0f, 0.001f, 0.05f, error, &moved));
  CHECK_EQ(eventsOf(doc, "walk")[0].dump(), std::string(R"({"name":"swing","from":0.0,"to":0.05})"));
}

TEST_CASE(animator_event_converts_between_point_and_window) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  int moved = -1;
  // The point at 0.5 becomes a tenth-of-clip window starting there (it sorts after the window at 0.2)
  CHECK(doc.convertEvent("base", "walk", 0, true, error, &moved));
  CHECK_EQ(moved, 1);
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"step","from":0.5,"to":0.6}])"));
  // A window becomes a point at its start
  CHECK(doc.convertEvent("base", "walk", 1, false, error, &moved));
  CHECK_EQ(moved, 1);
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"step","at":0.5}])"));
  // A window at the very end is moved back so its width fits
  CHECK(doc.setEventWindow("base", "walk", 0, 0.95f, 1.0f, 0.05f, error, &moved));
  CHECK_EQ(moved, 1); // the window at 0.95 sorts after the point at 0.5
  CHECK(doc.convertEvent("base", "walk", moved, false, error, &moved));
  CHECK(doc.convertEvent("base", "walk", moved, true, error, &moved));
  CHECK_EQ(eventsOf(doc, "walk")[moved].dump(), std::string(R"({"name":"swing","from":0.9,"to":1.0})"));
}

TEST_CASE(animator_event_rename_one_or_every_of_a_name_in_the_state) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  int added = -1;
  CHECK(doc.addEvent("base", "walk", "step", false, 0.8f, error, &added)); // a second "step", at 0.8
  CHECK_EQ(added, 2);
  CHECK(doc.renameEvent("base", "walk", 1, "kick", error)); // the one at 0.5 only
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"kick","at":0.5},{"name":"step","at":0.8}])"));
  CHECK(doc.renameEvents("base", "walk", "step", "beat", error)); // every "step" in this state
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"kick","at":0.5},{"name":"beat","at":0.8}])"));
  CHECK(!doc.renameEvent("base", "walk", 0, "", error)); // a name is needed
}

TEST_CASE(animator_event_delete_removes_one_and_is_refused_for_a_missing_one) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  CHECK(doc.deleteEvent("base", "walk", 0, error));
  CHECK_EQ(eventsOf(doc, "walk").dump(), std::string(R"([{"name":"swing","from":0.2,"to":0.4}])"));
  CHECK(!doc.deleteEvent("base", "walk", 1, error));
  CHECK(doc.sortEvents("base", "walk") == false); // one event: in order already
}

TEST_CASE(animator_event_sort_keeps_the_list_when_it_is_in_order_and_fixes_it_when_not) {
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  // Opening does not sort (the file is as written): the file's step at 0.5 comes before the window at 0.2 until an edit
  CHECK_EQ(eventsOf(doc, "walk")[0].value("name", std::string()), std::string("step"));
  CHECK(doc.sortEvents("base", "walk"));
  CHECK_EQ(eventsOf(doc, "walk").dump(),
           std::string(R"([{"name":"swing","from":0.2,"to":0.4},{"name":"step","at":0.5}])"));
  CHECK(!doc.sortEvents("base", "walk")); // in order now: nothing to do
}

TEST_CASE(animator_event_set_to_where_it_is_is_not_an_edit) {
  // A click on an event without a move writes its own time back: no revision, no dirty flag (so no undo step)
  TempDir dir;
  AnimatorDocument doc;
  std::string error;
  CHECK(openFile(doc, dir.file("machine.json", kEventMachine)));
  const unsigned revision = doc.revision();
  int moved = -1;
  CHECK(doc.setEventAt("base", "walk", 0, 0.5f, error, &moved));
  CHECK_EQ(moved, 0);
  CHECK(doc.setEventWindow("base", "walk", 1, 0.2f, 0.4f, 0.01f, error, &moved));
  CHECK_EQ(moved, 1);
  CHECK_EQ(doc.revision(), revision);
  CHECK(!doc.dirty());
  // A window moved whole keeps a width under the minimum it is given
  CHECK(doc.setEventWindow("base", "walk", 1, 0.6f, 0.605f, 0.005f, error, &moved));
  CHECK_EQ(eventsOf(doc, "walk")[moved].dump(), std::string(R"({"name":"swing","from":0.6,"to":0.605})"));
}
