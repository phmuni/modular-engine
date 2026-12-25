// Behavior trees by themselves (systems/ai/behaviorTree.h): what each node does, on a game that is only a table

#include "host.h"
#include "systems/ai/behaviorTree.h"
#include "testing.h"
#include <functional>
#include <set>

using json = nlohmann::json;

namespace {

struct FakeGame : BehaviorHost {
  std::map<std::string, Entity> names;
  std::map<Entity, glm::vec3> places;
  std::set<std::string> passing;                 // the conditions that hold
  std::map<std::string, BehaviorStatus> answers; // of the actions (Running when it is not here)
  std::vector<std::string> log;
  std::string agent = "idle", animation = "idle";
  float speed = 3.0f, left = 0.0f;
  bool sees = false, walks = true;
  int looks = 0, warnings = 0;
  std::function<void(BehaviorCall &)> during;
  std::function<void()> asked; // by a condition

  bool valid(Entity entity) const override { return places.count(entity) > 0; }
  glm::vec3 position(Entity entity) const override {
    const auto found = places.find(entity);
    return found == places.end() ? glm::vec3(0.0f) : found->second;
  }
  Entity find(Entity, const std::string &name) const override {
    const auto found = names.find(name);
    return found == names.end() ? -1 : found->second;
  }
  bool canSee(Entity, Entity, float, float, float) const override {
    ++const_cast<FakeGame *>(this)->looks;
    return sees;
  }
  bool moveTo(Entity, const glm::vec3 &point) override {
    log.push_back("walk " + std::to_string(static_cast<int>(point.x)));
    agent = "moving";
    return walks;
  }
  void stopMoving(Entity) override { log.push_back("stand"), agent = "idle"; }
  std::string agentState(Entity) const override { return agent; }
  float agentSpeed(Entity) const override { return speed; }
  void setAgentSpeed(Entity, float value) override { speed = value; }
  float turnTowards(Entity, const glm::vec3 &, float degrees) override { return left = std::max(left - degrees, 0.0f); }
  bool trigger(Entity, const std::string &name) override {
    log.push_back("trigger " + name);
    return true;
  }
  std::string animationState(Entity, const std::string &) const override { return animation; }
  BehaviorStatus action(Entity, BehaviorCall &call) override {
    if (call.stopped || call.time == 0.0f)
      log.push_back((call.stopped ? "stop " : "") + call.name + (call.with.empty() ? "" : ":" + call.with));
    if (during)
      during(call);
    const auto answer = answers.find(call.name);
    return answer == answers.end() ? BehaviorStatus::Running : answer->second;
  }
  bool condition(Entity, const std::string &name, const std::string &) override {
    if (asked)
      asked();
    return passing.count(name) > 0;
  }
  void warn(Entity, const std::string &) override { ++warnings; }
};

json action(const char *name) { return {{"type", "action"}, {"name", name}}; }
json condition(const char *name) { return {{"type", "condition"}, {"name", name}}; }
json with(const char *type, json children, json fields = json::object()) {
  fields["type"] = type;
  fields["children"] = std::move(children);
  return fields;
}
json file(json root) { return {{"format", "keep-behavior"}, {"root", std::move(root)}}; }

struct Scene {
  FakeGame game;
  BehaviorMemory memory;
  std::unique_ptr<BehaviorRun> run;

  explicit Scene(json root) {
    game.places[1] = glm::vec3(0.0f);
    game.names["player"] = 2;
    game.places[2] = glm::vec3(10.0f, 0.0f, 0.0f);
    run = std::make_unique<BehaviorRun>(1, parse(std::move(root)), memory);
  }
  static std::shared_ptr<const BehaviorTree> parse(json root) {
    auto tree = std::make_shared<BehaviorTree>();
    std::string error;
    BehaviorTree::parse("test", file(std::move(root)), {}, *tree, error);
    CHECK_EQ(error, std::string());
    return tree;
  }
  void tick(int turns = 1, float seconds = 0.1f) {
    for (int i = 0; i < turns; ++i)
      run->tick(seconds, game);
  }
  // What happened since the last call
  std::string said() {
    std::string text;
    for (const std::string &line : game.log)
      text += (text.empty() ? "" : ", ") + line;
    game.log.clear();
    return text;
  }
  BehaviorStatus root() const { return run->states()[0].status; }
};

constexpr auto kWorks = BehaviorStatus::Success;
constexpr auto kFails = BehaviorStatus::Failure;
constexpr auto kBusy = BehaviorStatus::Running;

} // namespace

TEST_CASE(behavior_selector_lets_the_more_important_child_take_over) {
  Scene scene(with("selector", {with("sequence", {condition("angry"), action("fight")}), action("rest")}));
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("rest"));
  scene.game.passing = {"angry"};
  scene.tick(3);
  // What ran ends before the other begins
  CHECK_EQ(scene.said(), std::string("stop rest, fight"));
  scene.game.passing.clear();
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("stop fight, rest"));
}

TEST_CASE(behavior_without_recheck_what_runs_goes_on_to_its_end) {
  const json off = {{"recheck", false}};
  Scene scene(with("selector", {with("sequence", {condition("angry"), action("fight")}, off), action("rest")}, off));
  scene.tick();
  scene.game.passing = {"angry"};
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("rest"));
  scene.game.answers["rest"] = kWorks;
  scene.tick(2);
  scene.game.passing.clear();
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("fight"));
}

TEST_CASE(behavior_an_action_that_must_finish_is_not_interrupted) {
  json strike = action("strike");
  strike["finish"] = true;
  Scene scene(with("selector", {with("sequence", {condition("hurt"), action("flee")}),
                                with("sequence", {condition("near"), strike}), action("rest")}));
  scene.game.passing = {"near"};
  scene.tick(2);
  scene.game.passing = {"hurt"};
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("strike"));
  scene.game.answers["strike"] = kWorks;
  scene.tick(2);
  CHECK_EQ(scene.said(), std::string("flee"));
  // Stopping the whole tree ends it all the same
  scene.game.answers.clear();
  scene.game.passing = {"near"};
  scene.tick(2);
  scene.said();
  scene.run->stop(scene.game);
  CHECK_EQ(scene.said(), std::string("stop strike"));
}

TEST_CASE(behavior_a_child_whose_checks_pass_but_fails_does_not_interrupt_every_turn) {
  Scene scene(with("selector", {with("sequence", {condition("sees"), action("reach")}), action("patrol")}));
  scene.game.answers["reach"] = kFails;
  scene.tick(3);
  scene.game.passing = {"sees"};
  scene.tick(9); // 0.9 s
  CHECK_EQ(scene.said(), std::string("patrol, stop patrol, reach, patrol"));
  scene.tick(5);
  CHECK_EQ(scene.said(), std::string("stop patrol, reach, patrol"));
}

TEST_CASE(behavior_a_target_out_of_reach_does_not_shake_the_character) {
  Scene scene(with("selector", {with("sequence", {condition("sees"), json{{"type", "move"}}}), action("patrol")}));
  scene.game.passing = {"sees"};
  scene.tick(2);
  scene.game.agent = "unreachable"; // the way is worked out a few turns later
  scene.tick(8);
  CHECK_EQ(scene.said(), std::string("walk 10, stand, patrol"));
}

TEST_CASE(behavior_sequence_does_not_do_again_what_is_done) {
  Scene scene(with("sequence", {action("draw"), condition("near"), action("strike"), action("sheathe")}));
  scene.game.passing = {"near"};
  scene.tick(2);
  CHECK_EQ(scene.said(), std::string("draw"));
  scene.game.answers["draw"] = kWorks;
  scene.tick(3);
  CHECK_EQ(scene.said(), std::string("strike"));
  CHECK(scene.root() == kBusy);
  scene.game.answers["strike"] = kWorks;
  scene.game.answers["sheathe"] = kWorks;
  scene.tick();
  CHECK_EQ(scene.said(), std::string("sheathe"));
  CHECK(scene.root() == kWorks);
}

TEST_CASE(behavior_parallel_holds_its_checks_and_ends_as_asked) {
  Scene all(with("parallel", {action("walk"), condition("safe"), action("sing")}));
  all.tick();
  CHECK_EQ(all.said(), std::string()); // nothing begins under a check that does not pass
  all.game.passing = {"safe"};
  all.tick();
  CHECK_EQ(all.said(), std::string("walk, sing"));
  all.game.answers["walk"] = kWorks;
  all.tick(2);
  CHECK(all.root() == kBusy);
  all.game.passing.clear();
  all.tick();
  CHECK(all.root() == kFails);
  CHECK_EQ(all.said(), std::string("stop sing"));

  Scene any(with("parallel", {action("walk"), action("sing")}, {{"until", "any"}}));
  any.tick();
  any.said();
  any.game.answers["sing"] = kWorks;
  any.tick();
  CHECK(any.root() == kWorks);
  CHECK_EQ(any.said(), std::string("stop walk"));
}

TEST_CASE(behavior_random_follows_the_weights_and_tries_another) {
  json never = action("never"), often = action("often"), fails = action("fails");
  never["weight"] = 0;
  often["weight"] = 1;
  fails["weight"] = 1000;
  Scene scene(with("random", {never, often, fails}));
  scene.game.answers = {{"often", kWorks}, {"fails", kFails}};
  int second = 0;
  for (int i = 0; i < 50; ++i) {
    scene.tick();
    CHECK(scene.root() == kWorks);
    const std::string said = scene.said();
    CHECK(said.find("never") == std::string::npos);
    second += said == "fails, often";
  }
  CHECK(second > 40);
}

TEST_CASE(behavior_modifiers_change_how_a_child_ends) {
  Scene invert(with("invert", {condition("dark")}));
  invert.tick();
  CHECK(invert.root() == kWorks);
  invert.game.passing = {"dark"};
  invert.tick();
  CHECK(invert.root() == kFails);

  Scene succeed(with("succeed", {action("try")}));
  succeed.game.answers["try"] = kFails;
  succeed.tick();
  CHECK(succeed.root() == kWorks);

  Scene repeat(with("repeat", {action("hit")}, {{"times", 3}}));
  repeat.game.answers["hit"] = kWorks;
  repeat.tick(2);
  CHECK(repeat.root() == kBusy);
  repeat.tick();
  CHECK(repeat.root() == kWorks);
  CHECK_EQ(repeat.said(), std::string("hit, hit, hit"));

  Scene limit(with("limit", {action("think")}, {{"seconds", 0.35}}));
  limit.tick(4);
  CHECK(limit.root() == kBusy);
  limit.tick();
  CHECK(limit.root() == kFails);
  CHECK_EQ(limit.said(), std::string("think, stop think"));

  Scene never(with("chance", {action("roar")}, {{"percent", 0}}));
  never.tick(20);
  CHECK_EQ(never.said(), std::string());
  Scene always(with("chance", {action("roar")}, {{"percent", 100}}));
  always.tick(20);
  CHECK_EQ(always.said(), std::string("roar"));
}

TEST_CASE(behavior_cooldown_counts_from_the_end_and_only_after_a_try) {
  Scene scene(
      with("selector", {with("cooldown", {with("sequence", {condition("near"), action("slam")})}, {{"seconds", 1}}),
                        action("rest")}));
  scene.game.answers["slam"] = kWorks;
  scene.tick(5);
  scene.game.passing = {"near"}; // a check that did not pass was no try
  scene.tick();
  CHECK_EQ(scene.said(), std::string("rest, stop rest, slam"));
  scene.tick(9);
  CHECK_EQ(scene.said(), std::string("rest"));
  scene.tick(2);
  CHECK(scene.said().find("stop rest, slam") == 0);
}

TEST_CASE(behavior_see_remembers_and_stores_the_place) {
  Scene scene({{"type", "see"}, {"remember", 1}, {"store", "lastSeen"}});
  scene.tick(3);
  CHECK(scene.root() == kFails);
  scene.game.sees = true;
  scene.tick(3);
  CHECK(scene.root() == kWorks);
  scene.game.sees = false;
  scene.tick(3); // it has looked again by now
  scene.game.places[2] = glm::vec3(50.0f);
  scene.tick(5);
  CHECK(scene.root() == kWorks);
  CHECK_NEAR(std::get<glm::vec3>(scene.memory["lastSeen"]).x, 10.0f, 1e-4f);
  scene.tick(8);
  CHECK(scene.root() == kFails);
  // Not a ray every turn
  scene.game.looks = 0;
  scene.tick(60, 1.0f / 60.0f);
  CHECK(scene.game.looks <= 8);
}

TEST_CASE(behavior_near_and_memory_checks) {
  Scene near({{"type", "near"}, {"distance", "$reach"}});
  near.memory["reach"] = 5.0f;
  near.tick();
  CHECK(near.root() == kFails);
  near.memory["reach"] = 11.0f;
  near.tick();
  CHECK(near.root() == kWorks);
  CHECK_EQ(near.game.warnings, 0);
  near.memory.erase("reach"); // the field's own value, and one warning
  near.tick(5);
  CHECK(near.root() == kFails);
  CHECK_EQ(near.game.warnings, 1);

  auto holds = [](json fields, BehaviorValue value) {
    fields["type"] = "check";
    fields["key"] = "it";
    Scene scene(fields);
    scene.memory["it"] = std::move(value);
    scene.tick();
    return scene.root() == kWorks;
  };
  CHECK(holds({{"is", "set"}}, 0.0f));
  CHECK(!holds({{"is", "set"}}, false));
  CHECK(holds({{"is", "unset"}}, std::monostate()));
  CHECK(holds({{"is", "unset"}}, BehaviorEntity{77})); // an entity that is gone is nothing
  CHECK(holds({{"is", "equal"}, {"value", 2}}, 2.0f));
  CHECK(holds({{"is", "different"}, {"value", "red"}}, std::string("blue")));
  CHECK(holds({{"is", "less"}, {"value", 3}}, 2.0f));
  CHECK(!holds({{"is", "greater"}, {"value", 3}}, std::string("many")));
}

TEST_CASE(behavior_move_follows_the_target_and_gives_the_speed_back) {
  Scene scene({{"type", "move"}, {"speed", 6}, {"within", 2}});
  scene.tick(5);
  CHECK_EQ(scene.said(), std::string("walk 10"));
  CHECK_NEAR(scene.game.speed, 6.0f, 1e-5f);
  scene.game.places[2].x = 20.0f;
  scene.tick(5);
  CHECK_EQ(scene.said(), std::string("walk 20"));
  scene.game.places[1].x = 18.5f;
  scene.tick();
  CHECK(scene.root() == kWorks);
  CHECK_EQ(scene.said(), std::string("stand"));
  CHECK_NEAR(scene.game.speed, 3.0f, 1e-5f);
  scene.tick(); // there already
  CHECK_EQ(scene.said(), std::string());
  scene.game.places[1].x = 0.0f;
  scene.tick();
  scene.game.agent = "unreachable";
  scene.tick();
  CHECK(scene.root() == kFails);
}

TEST_CASE(behavior_move_as_near_as_it_can_waits_for_a_way) {
  Scene scene({{"type", "move"}, {"nearest", true}, {"within", 1}});
  scene.game.walks = false; // no ground near the target now
  scene.tick(5);
  CHECK(scene.root() == kBusy);
  CHECK_EQ(scene.said(), std::string("walk 10, walk 10"));
  scene.game.walks = true;
  scene.tick(4);
  scene.game.agent = "unreachable";
  scene.tick(10);
  CHECK(scene.root() == kBusy);
  CHECK_EQ(scene.said(), std::string("walk 10")); // once: it is on its way to the nearest point
}

TEST_CASE(behavior_values_of_the_tree_are_for_who_has_no_own) {
  json data = file(
      with("selector", {json{{"type", "near"}, {"distance", "$reach"}}, json{{"type", "tree"}, {"file", "part"}}}));
  data["values"] = {{"reach", 5}};
  json part = file(json{{"type", "wait"}, {"seconds", "$pause"}});
  part["values"] = {{"reach", 1}, {"pause", 3}};
  BehaviorTree tree;
  std::string error;
  const auto load = [&](const std::string &, std::string &) { return &part; };
  CHECK(BehaviorTree::parse("main", data, load, tree, error));
  CHECK(tree.values["reach"] == BehaviorValue(5.0f)); // the outer file's, over the part's
  CHECK(tree.values["pause"] == BehaviorValue(3.0f));
  CHECK_EQ(tree.references().size(), size_t(2));
  CHECK(tree.references()[0].second == BehaviorValue(5.0f));

  Scene scene(json{{"type", "wait"}});
  scene.run = std::make_unique<BehaviorRun>(1, std::make_shared<BehaviorTree>(tree), scene.memory);
  scene.tick();
  CHECK(scene.run->states()[1].status == kFails);
  scene.memory["reach"] = 20.0f;
  scene.run = std::make_unique<BehaviorRun>(1, std::make_shared<BehaviorTree>(tree), scene.memory);
  scene.tick();
  CHECK(scene.root() == kWorks);
  CHECK_EQ(scene.game.warnings, 0);
  data["values"] = {{"reach", {1, 2}}};
  CHECK_EQ(BehaviorTree::check(data).size(), size_t(1));
  data["values"] = 3;
  CHECK_EQ(BehaviorTree::check(data)[0].node, -1);
}

TEST_CASE(behavior_patrol_goes_to_the_next_point_each_time) {
  Scene scene({{"type", "patrol"}, {"points", "$round"}});
  scene.game.names["A"] = 3;
  scene.game.names["B"] = 4;
  scene.game.places[3] = glm::vec3(3.0f, 0.0f, 0.0f);
  scene.game.places[4] = glm::vec3(4.0f, 0.0f, 0.0f);
  scene.memory["round"] = std::string(" A , B ");
  for (int i = 0; i < 3; ++i) {
    scene.tick();
    CHECK(scene.root() == kBusy);
    scene.game.agent = "arrived";
    scene.tick();
    CHECK(scene.root() == kWorks);
  }
  CHECK_EQ(scene.said(), std::string("walk 3, stand, walk 4, stand, walk 3, stand"));
  scene.memory["round"] = std::string("Nowhere");
  scene.tick(3);
  CHECK(scene.root() == kFails);
  CHECK_EQ(scene.game.warnings, 1);
}

TEST_CASE(behavior_face_wait_set_and_trigger) {
  Scene face({{"type", "face"}, {"speed", 100}, {"angle", 5}});
  face.game.left = 25.0f;
  face.tick(1);
  CHECK(face.root() == kBusy);
  face.tick(2);
  CHECK(face.root() == kWorks);

  Scene wait({{"type", "wait"}, {"seconds", 0.45}});
  wait.tick(5);
  CHECK(wait.root() == kBusy);
  wait.tick();
  CHECK(wait.root() == kWorks);

  Scene set({{"type", "set"}, {"key", "$phase"}, {"value", 2}});
  set.tick();
  CHECK(set.memory.count("phase") == 1);
  Scene forget({{"type", "set"}, {"key", "phase"}});
  forget.memory["phase"] = 2.0f;
  forget.tick();
  CHECK(forget.memory.empty());

  Scene trigger({{"type", "trigger"}, {"name", "attack"}});
  trigger.tick(2);
  CHECK(trigger.root() == kBusy);
  trigger.game.animation = "swing";
  trigger.tick(3);
  CHECK(trigger.root() == kBusy);
  trigger.game.animation = "idle";
  trigger.tick();
  CHECK(trigger.root() == kWorks);
  CHECK_EQ(trigger.said(), std::string("trigger attack"));
  trigger.tick(12); // no transition takes it
  CHECK_EQ(trigger.said(), std::string("trigger attack, trigger attack"));
}

TEST_CASE(behavior_an_action_may_stop_the_tree_it_runs_in) {
  Scene scene(with("sequence", {action("die"), action("never")}));
  scene.game.answers["die"] = kWorks;
  scene.game.during = [&](BehaviorCall &) { scene.run->stop(scene.game); };
  scene.tick();
  CHECK_EQ(scene.said(), std::string("die"));
  CHECK(!scene.run->states()[0].running);

  Scene busy(with("selector", {action("die"), action("never")}));
  busy.game.during = [&](BehaviorCall &) { busy.run->stop(busy.game); };
  busy.tick();
  CHECK_EQ(busy.said(), std::string("die, stop die"));
}

TEST_CASE(behavior_a_check_may_stop_the_tree_while_a_later_node_runs) {
  Scene scene(with("sequence", {condition("calm"), {{"type", "move"}, {"target", "player"}, {"speed", 1}}}));
  scene.game.passing = {"calm"};
  scene.tick(2);
  CHECK_NEAR(scene.game.speed, 1.0f, 1e-5f);
  scene.said();
  scene.game.asked = [&] { scene.run->stop(scene.game); };
  scene.tick();
  CHECK_EQ(scene.said(), std::string("stand")); // it did not get its turn, and it ended
  CHECK_NEAR(scene.game.speed, 3.0f, 1e-5f);
  CHECK(!scene.run->states()[2].running);
}

TEST_CASE(behavior_nothing_is_done_after_an_action_destroyed_the_entity) {
  Scene scene(with("sequence", {action("explode"), condition("calm"), action("next")}));
  scene.game.answers["explode"] = kWorks;
  scene.game.passing = {"calm"};
  int asked = 0;
  scene.game.asked = [&] { ++asked; };
  scene.game.during = [&](BehaviorCall &) { scene.game.places.erase(1); };
  scene.tick();
  CHECK_EQ(scene.said(), std::string("explode"));
  CHECK_EQ(asked, 0);
}

TEST_CASE(behavior_two_moves_at_once_give_the_first_speed_back) {
  const json slow = {{"type", "move"}, {"target", "player"}, {"speed", 1}};
  const json fast = {{"type", "move"}, {"target", "player"}, {"speed", 5}};
  Scene scene(with("parallel", {condition("calm"), slow, fast}));
  scene.game.passing = {"calm"};
  scene.tick(2);
  CHECK_NEAR(scene.game.speed, 5.0f, 1e-5f);
  scene.game.passing.clear();
  scene.tick();
  CHECK_NEAR(scene.game.speed, 3.0f, 1e-5f);
}

TEST_CASE(behavior_a_new_version_goes_on_only_when_values_changed) {
  json root = with("sequence", {action("aim"), json{{"type", "wait"}, {"seconds", 5}}});
  Scene scene(root);
  scene.tick(2);
  scene.said();
  root["children"][1]["seconds"] = 1;
  scene.run->setTree(Scene::parse(root), scene.game);
  scene.tick(2);
  CHECK_EQ(scene.said(), std::string());
  root["children"].push_back(action("fire"));
  scene.run->setTree(Scene::parse(root), scene.game);
  scene.tick(2);
  CHECK_EQ(scene.said(), std::string("stop aim, aim"));
}

TEST_CASE(behavior_files_with_problems_are_refused) {
  auto problem = [](json data) {
    const std::vector<BehaviorProblem> problems = BehaviorTree::check(data);
    return problems.empty() ? std::string("none") : std::to_string(problems[0].node) + " " + problems[0].text;
  };
  CHECK_EQ(problem(json::array()), std::string("-1 it is not a behavior tree (\"format\": \"keep-behavior\")"));
  CHECK_EQ(problem({{"format", "keep-behavior"}}), std::string("-1 it has no root"));
  CHECK_EQ(problem(file(7)), std::string("0 a node must be an object"));
  CHECK_EQ(problem(file({{"type", "dance"}})), std::string("0 there is no node of type \"dance\""));
  CHECK_EQ(problem(file(with("selector", json::array()))), std::string("0 it needs a child"));
  CHECK_EQ(problem(file(with("selector", {with("invert", {condition("a"), condition("b")})}))),
           std::string("1 it can only have one child"));
  CHECK_EQ(problem(file(with("selector", {condition("a"), condition("")}))), std::string("2 \"name\" is empty"));
  CHECK_EQ(problem(file({{"type", "wait"}, {"seconds", -1}})),
           std::string("0 \"seconds\" must be a number, 0 or more, or a $name"));
  CHECK_EQ(problem(file({{"type", "wait"}, {"seconds", "$pause"}})), std::string("none"));
  CHECK_EQ(problem(file({{"type", "near"}, {"when", "soon"}})), std::string("0 \"when\" has a value it does not know"));
  json deep = {{"type", "wait"}};
  for (int i = 0; i < 100; ++i)
    deep = with("succeed", {deep});
  CHECK(problem(file(deep)).find("too big") != std::string::npos);
}

TEST_CASE(behavior_a_tree_runs_others_but_not_itself) {
  std::map<std::string, json> files = {
      {"main", file(with("selector", {json{{"type", "tree"}, {"file", "strike"}}, action("rest")}))},
      {"strike", file(with("sequence", {condition("near"), action("hit")}))},
      {"loop", file(with("selector", {json{{"type", "tree"}, {"file", "loop"}}}))},
      {"lost", file({{"type", "tree"}, {"file", "missing"}})}};
  const auto load = [&](const std::string &path, std::string &error) -> const json * {
    const auto found = files.find(path);
    error = "file not found";
    return found == files.end() ? nullptr : &found->second;
  };
  BehaviorTree tree;
  std::string error;
  CHECK(BehaviorTree::parse("main", files["main"], load, tree, error));
  CHECK_EQ(tree.nodes.size(), size_t(6));
  CHECK_EQ(tree.files.size(), size_t(2));
  CHECK_EQ(tree.nodes[2].file, 1);
  CHECK_EQ(tree.nodes[2].number, 0);
  CHECK_EQ(tree.nodes[5].number, 2); // numbered as its own file is
  CHECK(tree.nodes[1].gated);
  CHECK(!BehaviorTree::parse("loop", files["loop"], load, tree, error));
  CHECK(error.find("runs itself") != std::string::npos);
  CHECK(!BehaviorTree::parse("lost", files["lost"], load, tree, error));
  CHECK_EQ(error, std::string("missing: file not found"));
  CHECK_EQ(tree.files.size(), size_t(2)); // so it is read again when the file is there
}

TEST_CASE(behavior_nodes_are_described_by_their_fields) {
  CHECK_EQ(describeBehaviorNode({{"type", "see"}}), std::string("player, within 12"));
  CHECK_EQ(describeBehaviorNode({{"type", "near"}, {"when", "farther"}, {"distance", "$reach"}}),
           std::string("player, farther than $reach"));
  CHECK_EQ(describeBehaviorNode({{"type", "check"}, {"key", "phase"}, {"is", "greater"}, {"value", 1}}),
           std::string("phase > 1"));
  CHECK_EQ(describeBehaviorNode({{"type", "wait"}, {"seconds", 1}, {"upTo", 2.5}}), std::string("1 to 2.5 s"));
  CHECK_EQ(describeBehaviorNode({{"type", "nothing"}}), std::string());
}
