// Behavior trees in the engine: actions in C++, files that change, scenes, and what the editor asks about them

#include "components/behavior.h"
#include "components/componentJson.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/jsonFile.h"
#include "host.h"
#include "systems/ai/behaviorSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <filesystem>
#include <memory>

using json = nlohmann::json;

namespace {
json tree(json root) { return {{"format", "keep-behavior"}, {"root", std::move(root)}}; }
json node(const char *type, json fields = json::object()) {
  fields["type"] = type;
  return fields;
}
BehaviorSystem &behaviors(Engine &engine) { return engine.getSystemManager().getSystem<BehaviorSystem>(); }
} // namespace

TEST_CASE(behavior_actions_in_cpp_run_until_they_end) {
  struct Seen {
    int calls = 0, starts = 0, stops = 0;
    bool angry = true;
    std::string with;
  };
  auto seen = std::make_shared<Seen>();
  engine.registerCondition("angry", [seen](GameEntity &, const std::string &) { return seen->angry; });
  engine.registerAction("charge", [seen](GameEntity &entity, const BehaviorCall &call) {
    CHECK_EQ(entity.name(), std::string("Bull"));
    seen->with = call.with;
    if (call.stopped) {
      ++seen->stops;
      return BehaviorStatus::Failure;
    }
    ++seen->calls;
    seen->starts += call.time == 0.0f;
    return call.time >= 0.25f ? BehaviorStatus::Success : BehaviorStatus::Running;
  });
  const std::string path = testing::tempDir("behavior_cpp") + "/bull.behavior.json";
  CHECK(JsonFile::write(path, tree(node("sequence", {{"children",
                                                      {node("condition", {{"name", "angry"}}),
                                                       node("action", {{"name", "charge"}, {"with", "$horns"}})}}}))));
  EntityDesc desc;
  desc.behavior = path;
  GameEntity bull = engine.create("Bull", desc);
  bull.setMemory("horns", std::string("sharp"));
  steps.seconds(0.2f, [=]() {
    CHECK_EQ(seen->starts, 1);
    CHECK(seen->calls > 8);
    CHECK_EQ(seen->with, std::string("sharp"));
  });
  steps.seconds(0.2f, [=]() {
    CHECK_EQ(seen->starts, 2);
    CHECK_EQ(seen->stops, 0);
    seen->angry = false;
  });
  steps.step(2, [=]() { CHECK_EQ(seen->stops, 1); });
}

TEST_CASE(behavior_files_are_read_again_and_edits_run_at_once) {
  const std::string path = testing::tempDir("behavior_reload") + "/a.behavior.json";
  const auto sets = [](int value) { return tree(node("set", {{"key", "version"}, {"value", value}})); };
  CHECK(JsonFile::write(path, sets(1)));
  EntityDesc desc;
  desc.behavior = path;
  GameEntity entity = engine.create("Reader", desc);
  const auto version = [entity]() {
    const BehaviorValue value = entity.memory("version");
    return std::holds_alternative<float>(value) ? std::get<float>(value) : 0.0f;
  };
  steps.step(3, [=, &engine]() {
    CHECK_NEAR(version(), 1.0f, 1e-5f);
    CHECK(behaviors(engine).setSource(path, sets(2))); // the editor, before it saves
    CHECK(!behaviors(engine).setSource(path, tree(node("selector"))));
  });
  steps.step(2, [=]() {
    CHECK_NEAR(version(), 2.0f, 1e-5f);
    CHECK(JsonFile::write(path, sets(3)));
    std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(5));
  });
  steps.until([=]() { return version() == 3.0f; }, "the file is read again", 90,
              [=]() {
                CHECK(JsonFile::write(path, json::array())); // a broken one leaves what runs as it was
                std::filesystem::last_write_time(path,
                                                 std::filesystem::last_write_time(path) + std::chrono::seconds(10));
                GameEntity(entity).setMemory("version", 0.0f);
              });
  steps.seconds(1.0f, [=]() { CHECK_NEAR(version(), 3.0f, 1e-5f); });
}

TEST_CASE(behavior_values_come_from_the_component_and_scenes_keep_them) {
  const std::string dir = testing::tempDir("behavior_scene");
  const std::string path = dir + "/a.behavior.json";
  CHECK(JsonFile::write(path, tree(node("wait"))));
  GameEntity entity = engine.create("Guard");
  entity.setBehavior(path);
  auto &component = *engine.tryGet<Behavior>(entity.id());
  component.values["reach"] = 2.5f;
  component.values["patrol"] = std::string("A, B");
  steps.step(2, [=, &engine]() mutable {
    CHECK(entity.memory("reach") == BehaviorValue(2.5f));
    entity.setMemory("reach", 9.0f);
    engine.tryGet<Behavior>(entity.id())->values["patrol"] = std::string("C");
  });
  steps.step(2, [=, &engine]() mutable {
    CHECK(entity.memory("reach") == BehaviorValue(9.0f)); // the game's, until the component's changes
    CHECK(entity.memory("patrol") == BehaviorValue(std::string("C")));
    const Behavior &saved = *engine.tryGet<Behavior>(entity.id());
    json written = saved;
    CHECK_EQ(written["values"]["patrol"].get<std::string>(), std::string("C"));
    const Behavior read = written.get<Behavior>();
    CHECK_EQ(read.path, path);
    CHECK(read.enabled);
    CHECK(read.values == saved.values);
    const json off = {{"path", "x"}, {"enabled", false}};
    CHECK(!off.get<Behavior>().enabled);
    engine.tryGet<Behavior>(entity.id())->values.erase("reach");
  });
  steps.step(2, [=]() { CHECK(entity.memory("reach") == BehaviorValue()); }); // the tree's own again: it has none
}

TEST_CASE(behavior_actions_in_cpp_do_not_depend_on_a_script_that_failed) {
  const std::string dir = testing::tempDir("behavior_broken");
  CHECK(JsonFile::writeText(dir + "/a.lua", "properties = { fails = false }\n"
                                            "function onUpdate(self) if self.fails then error('it failed') end end"));
  CHECK(JsonFile::write(
      dir + "/a.behavior.json",
      tree(node("sequence",
                {{"children", {node("condition", {{"name", "calm"}}), node("action", {{"name", "burn"}})}}}))));
  auto calls = std::make_shared<int>(0);
  auto stops = std::make_shared<int>(0);
  auto calm = std::make_shared<bool>(true);
  engine.registerCondition("calm", [calm](GameEntity &, const std::string &) { return *calm; });
  engine.registerAction("burn", [calls, stops](GameEntity &, const BehaviorCall &call) {
    ++*(call.stopped ? stops : calls);
    return BehaviorStatus::Running;
  });
  EntityDesc desc;
  desc.script = dir + "/a.lua";
  desc.behavior = dir + "/a.behavior.json";
  const GameEntity entity = engine.create("Torch", desc);
  auto before = std::make_shared<int>(0);
  steps.step(4, [=, &engine]() {
    CHECK(*calls > 0);
    engine.tryGet<Script>(entity.id())->properties["fails"] = true;
  });
  steps.step(3, [=]() { *before = *calls; });
  steps.step(3, [=]() {
    CHECK(*calls > *before);
    *calm = false;
  });
  steps.step(2, [=]() { CHECK_EQ(*stops, 1); });
}

TEST_CASE(behavior_the_file_comes_back_whatever_the_editor_gave) {
  const std::string path = testing::tempDir("behavior_back") + "/a.behavior.json";
  const auto sets = [](int value) { return tree(node("set", {{"key", "version"}, {"value", value}})); };
  CHECK(JsonFile::write(path, sets(1)));
  EntityDesc desc;
  desc.behavior = path;
  GameEntity entity = engine.create("Reader", desc);
  steps.step(3, [=, &engine]() {
    CHECK(behaviors(engine).setSource(path, sets(2)));
    CHECK(JsonFile::write(path, sets(3))); // by another program, meanwhile
    behaviors(engine).reload(path);
  });
  steps.step(2, [=, &engine]() mutable {
    CHECK(entity.memory("version") == BehaviorValue(3.0f));
    CHECK(JsonFile::write(path, tree(node("selector")))); // with a problem, that the editor's version does not have
    CHECK(behaviors(engine).setSource(path, sets(4)));
  });
  steps.step(2, [=, &engine]() mutable {
    CHECK(entity.memory("version") == BehaviorValue(4.0f));
    behaviors(engine).reload(path);
    entity.setMemory("version", 0.0f);
  });
  steps.step(2, [=, &engine]() {
    CHECK(entity.memory("version") == BehaviorValue(0.0f)); // nothing runs
    CHECK(behaviors(engine).running(path).empty());
  });
}

TEST_CASE(behavior_the_editor_sees_where_an_entity_is) {
  const std::string dir = testing::tempDir("behavior_view");
  const std::string path = dir + "/a.behavior.json", part = dir + "/part.behavior.json";
  CHECK(JsonFile::write(
      part, tree(node("sequence",
                      {{"children", {node("set", {{"key", "x"}, {"value", 1}}), node("wait", {{"seconds", 60}})}}}))));
  CHECK(JsonFile::write(
      path,
      tree(node("selector",
                {{"children", {node("check", {{"key", "never"}}), node("tree", {{"file", part}}), node("wait")}}}))));
  EntityDesc desc;
  desc.behavior = path;
  const GameEntity entity = engine.create("Guard", desc);
  engine.create("Other");
  steps.step(4, [=, &engine]() {
    const auto nodes = behaviors(engine).view(entity.id(), path);
    CHECK_EQ(nodes.size(), size_t(4));
    if (nodes.size() != 4)
      return;
    CHECK(nodes[0].running);
    CHECK(!nodes[1].running && nodes[1].status == BehaviorStatus::Failure && nodes[1].ago >= 0.0);
    CHECK(nodes[2].running);
    CHECK(nodes[3].ago < 0.0); // never had a turn
    const auto inside = behaviors(engine).view(entity.id(), part);
    CHECK_EQ(inside.size(), size_t(3));
    CHECK(inside.size() == 3 && inside[2].running);
    CHECK(behaviors(engine).running(part) == std::vector<Entity>{entity.id()});
    CHECK(behaviors(engine).view(entity.id(), "other").empty());
  });
}
