// Animation state machines: the cross-fade a transition starts, a manual play, the blend of a state, a state change
// listener, and the machine kept by scenes and prefabs. The Lua side is in tests/lua/animator.lua.

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/mesh.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

namespace {
const std::string kMachine = "../tests/fixtures/animators/machine.json";
const std::string kModel = "models/tentacle/tentacle.glb";
} // namespace

TEST_CASE(animator_transition_cross_fades) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  CHECK_EQ(entity.animationState(), std::string("idle"));
  CHECK_EQ(engine.get<Animator>(id).clip, std::string("Sway"));
  CHECK(engine.get<Animator>(id).fadeFrom.empty());

  entity.setParam("speed", 1.0f);
  steps.step(2, [&engine, entity, id]() {
    // The state changed on the first frame; the clips fade over 0.5 s
    CHECK_EQ(entity.animationState(), std::string("walk"));
    const Animator &animator = engine.get<Animator>(id);
    CHECK_EQ(animator.clip, std::string("Twist"));
    CHECK_EQ(animator.fadeFrom, std::string("Sway"));
    CHECK_NEAR(animator.fadeDuration, 0.5f, 1e-5f);
    CHECK_NEAR(animator.speed, 2.0f, 1e-5f);
    CHECK(animator.fadeElapsed < 0.2f);
  });
  steps.seconds(0.6f, [&engine, id]() {
    const Animator &animator = engine.get<Animator>(id);
    CHECK(animator.fadeFrom.empty()); // the fade is over
    CHECK_EQ(animator.clip, std::string("Twist"));
  });
}

TEST_CASE(animator_manual_play_overrides_until_the_next_state_change) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  const Entity id = entity.id();
  entity.play("Twist", 0.0f);
  CHECK(engine.get<AnimationStateMachine>(id).manual);
  steps.step(5, [&engine, entity, id]() {
    // Still idle for the machine, and the clip played by hand stays
    CHECK_EQ(entity.animationState(), std::string("idle"));
    CHECK_EQ(engine.get<Animator>(id).clip, std::string("Twist"));
    engine.entity(id).setParam("speed", 1.0f);
  });
  steps.step(3, [&engine, entity, id]() {
    CHECK_EQ(entity.animationState(), std::string("walk"));
    CHECK(!engine.get<AnimationStateMachine>(id).manual);
    CHECK_EQ(engine.get<Animator>(id).clip, std::string("Twist"));
    engine.entity(id).setParam("speed", 0.0f);
  });
  steps.step(3, [&engine, entity, id]() {
    CHECK_EQ(entity.animationState(), std::string("idle"));
    CHECK_EQ(engine.get<Animator>(id).clip, std::string("Sway"));
  });
}

TEST_CASE(animator_blend_state_mixes_two_clips_by_a_parameter) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator("../tests/fixtures/animators/blend.json");
  const Entity id = entity.id();
  entity.setParam("speed", 1.0f); // a quarter of the way from Sway (0) to Twist (4)
  steps.step(3, [&engine, id]() {
    const Animator &animator = engine.get<Animator>(id);
    CHECK_EQ(animator.clip, std::string("Sway"));
    CHECK_EQ(animator.blend.size(), size_t(2));
    if (animator.blend.size() == 2) {
      CHECK_EQ(animator.blend[1].clip, std::string("Twist"));
      CHECK_NEAR(animator.blend[0].share, 0.75f, 1e-5f);
      CHECK_NEAR(animator.blend[1].share, 0.25f, 1e-5f);
    }
    CHECK(animator.time >= 0.0f && animator.time <= 1.0f); // a phase while blending
  });
}

namespace {
// The shares of a blend's clips, by their names, with the parameters at `x`, `y`
std::map<std::string, float> sharesAt(const AnimationGraph::State &state, float x, float y) {
  std::vector<float> shares;
  state.blendShares({x, y}, shares);
  std::map<std::string, float> named;
  float sum = 0.0f;
  for (size_t i = 0; i < shares.size(); ++i) {
    CHECK(shares[i] >= 0.0f && shares[i] <= 1.0f);
    named[state.blend[i].clip] += shares[i];
    sum += shares[i];
  }
  CHECK_NEAR(sum, 1.0f, 1e-5f);
  return named;
}

AnimationGraph parsed(const char *text) {
  AnimationGraph graph;
  std::string error;
  CHECK(AnimationGraph::parse(nlohmann::json::parse(text), graph, error));
  CHECK_EQ(error, std::string());
  return graph;
}

const char *kEightWays = R"({"params": {"side": "float", "ahead": "float"}, "states": [{"name": "move", "blend": {
  "param": ["side", "ahead"], "clips": [{"clip": "idle", "at": [0, 0]},
    {"clip": "n", "at": [0, 2]}, {"clip": "ne", "at": [1.4, 1.4]}, {"clip": "e", "at": [2, 0]},
    {"clip": "se", "at": [1.4, -1.4]}, {"clip": "s", "at": [0, -2]}, {"clip": "sw", "at": [-1.4, -1.4]},
    {"clip": "w", "at": [-2, 0]}, {"clip": "nw", "at": [-1.4, 1.4]}]}}]})";
} // namespace

// Along one parameter: the two at either side by how near they are, and one alone at its own place and past the ends
TEST_CASE(animator_blend_shares_by_one_parameter) {
  (void)engine;
  const AnimationGraph graph = parsed(R"({"params": {"speed": "float"}, "states": [{"name": "move", "blend": {
    "param": "speed", "clips": [{"clip": "run", "at": 4}, {"clip": "idle", "at": 0}, {"clip": "walk", "at": 1}]}}]})");
  const AnimationGraph::State &move = graph.base.states[0];
  CHECK_NEAR(sharesAt(move, 0.25f, 0.0f)["walk"], 0.25f, 1e-5f);
  CHECK_NEAR(sharesAt(move, 0.25f, 0.0f)["idle"], 0.75f, 1e-5f);
  CHECK_NEAR(sharesAt(move, 2.5f, 0.0f)["walk"], 0.5f, 1e-5f);
  CHECK_NEAR(sharesAt(move, 2.5f, 0.0f)["run"], 0.5f, 1e-5f);
  CHECK_NEAR(sharesAt(move, 1.0f, 0.0f)["walk"], 1.0f, 1e-5f);
  CHECK_NEAR(sharesAt(move, -3.0f, 0.0f)["idle"], 1.0f, 1e-5f);
  CHECK_NEAR(sharesAt(move, INFINITY, 0.0f)["run"], 1.0f, 1e-3f);
}

// On a plane: one alone at its own place, the two around a direction between them, none of the opposite ways
TEST_CASE(animator_blend_shares_by_two_parameters) {
  (void)engine;
  const AnimationGraph graph = parsed(kEightWays);
  const AnimationGraph::State &move = graph.base.states[0];
  for (const AnimationGraph::BlendPoint &point : move.blend)
    CHECK_NEAR(sharesAt(move, point.at.x, point.at.y)[point.clip], 1.0f, 1e-4f);
  auto between = sharesAt(move, 0.75f, 1.75f); // north by north-east
  CHECK(between["n"] > 0.3f && between["ne"] > 0.3f);
  CHECK_NEAR(between["n"] + between["ne"], 1.0f, 0.15f);
  CHECK_NEAR(between["s"] + between["sw"] + between["w"], 0.0f, 1e-5f);
  auto slow = sharesAt(move, 0.0f, 1.0f); // halfway to a walk ahead
  CHECK(slow["idle"] > 0.3f && slow["n"] > 0.3f);
  CHECK_NEAR(slow["ne"], slow["nw"], 1e-5f);
  CHECK(sharesAt(move, 0.0f, 50.0f)["n"] > 0.5f); // far past them all
  CHECK_NEAR(sharesAt(move, std::nanf(""), 1.0f)[move.blend.front().clip], 1.0f, 1e-5f);
  // Nothing jumps: a small step of the parameters is a small change of every share
  auto last = sharesAt(move, 2.5f, 0.0f);
  for (int i = 1; i <= 360; ++i) {
    const float angle = glm::radians(static_cast<float>(i));
    auto now = sharesAt(move, 2.5f * std::cos(angle), 2.5f * std::sin(angle));
    for (const auto &[clip, share] : now)
      CHECK(std::fabs(share - last[clip]) < 0.08f);
    last = now;
  }
}

TEST_CASE(animator_blend_by_two_parameters_refuses_what_it_cannot_read) {
  (void)engine;
  const std::pair<const char *, const char *> wrong[] = {
      {R"("param": ["side"], "clips": [{"clip": "a", "at": [0, 0]}])", "list of two"},
      {R"("param": ["side", 3], "clips": [{"clip": "a", "at": [0, 0]}])", "list of two"},
      {R"("param": ["side", "nope"], "clips": [{"clip": "a", "at": [0, 0]}])", "\"nope\" is not one"},
      {R"("param": ["side", "flag"], "clips": [{"clip": "a", "at": [0, 0]}])", "\"flag\" is not one"},
      {R"("param": ["side", "ahead"], "clips": [{"clip": "a", "at": 1}])", "list of two numbers"},
      {R"("param": ["side", "ahead"], "clips": [{"clip": "a", "at": [0, "x"]}])", "list of two numbers"},
      {R"("param": "side", "clips": [{"clip": "a", "at": 1, "speed": 0}])", "above 0"},
  };
  for (const auto &[blend, reason] : wrong) {
    AnimationGraph graph;
    std::string error;
    const std::string text = std::string(R"({"params": {"side": "float", "ahead": "float", "flag": "bool"},
      "states": [{"name": "move", "blend": {)") +
                             blend + "}}]}";
    CHECK(!AnimationGraph::parse(nlohmann::json::parse(text), graph, error));
    if (error.find(reason) == std::string::npos)
      testing::context().fail(std::string(blend) + ": \"" + error + "\" does not say \"" + reason + "\"");
  }
}

// The machine plays it: the clips around the parameters, in step, at the pace of the mix of their lengths, each at its
// own speed; and the character feeds the two parameters by where it faces
TEST_CASE(animator_blend_by_two_parameters_plays_and_follows_the_character) {
  const std::string file = testing::tempDir("blend2d") + "/moves.json";
  std::ofstream(file) << R"({"params": {"side": {"type": "float", "source": "sideSpeed"},
    "ahead": {"type": "float", "source": "forwardSpeed"}}, "states": [{"name": "move", "blend": {
    "param": ["side", "ahead"], "clips": [{"clip": "Idle", "at": [0, 0]}, {"clip": "Walking_A", "at": [0, 2]},
      {"clip": "Walking_Backwards", "at": [0, -2], "speed": 2}, {"clip": "Running_Strafe_Left", "at": [-2, 0]},
      {"clip": "Running_Strafe_Right", "at": [2, 0]}]}}]})";
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(60, 1, 60).body(BodyType::Static));
  GameEntity walker = engine.create("Walker", Desc("models/knight/knight.glb").at(0, 0.9f, 0).character());
  walker.setAnimator(file);
  walker.setRotation(glm::vec3(0, 90, 0)); // faces -X, so its right is -Z
  const Entity id = walker.id();
  const auto walk = [walker](const glm::vec3 &velocity) { GameEntity(walker).move(velocity); };
  const auto plays = [&engine, id](const char *clip) {
    const Animator &animator = engine.get<Animator>(id);
    float share = 0.0f;
    for (const ClipShare &each : animator.blend)
      if (each.clip == clip)
        share = each.share;
    if (share < 0.95f)
      testing::context().fail(std::string(clip) + " plays by " + std::to_string(share));
    CHECK(animator.time >= 0.0f && animator.time <= 1.0f);
  };
  const std::pair<glm::vec3, const char *> ways[] = {{{-2, 0, 0}, "Walking_A"},
                                                     {{2, 0, 0}, "Walking_Backwards"},
                                                     {{0, 0, -2}, "Running_Strafe_Right"},
                                                     {{0, 0, 2}, "Running_Strafe_Left"},
                                                     {{0, 0, 0}, "Idle"}};
  for (const std::pair<glm::vec3, const char *> &way : ways) {
    for (int frame = 0; frame < 20; ++frame)
      steps.step(1, [walk, way] { walk(way.first); });
    steps.step(0, [plays, way] { plays(way.second); });
  }
  // Backwards at twice its pace: the phase goes round in half the clip's length
  for (int frame = 0; frame < 20; ++frame)
    steps.step(1, [walk] { walk({2, 0, 0}); });
  auto before = std::make_shared<float>(0.0f);
  steps.step(0, [&engine, id, before] { *before = engine.get<Animator>(id).time; });
  for (int frame = 0; frame < 6; ++frame)
    steps.step(1, [walk] { walk({2, 0, 0}); });
  steps.step(0, [&engine, id, before] {
    const MeshAnimation *animation =
        engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(id).meshHandle).getAnimation();
    const float length = animation->clips[animation->findClip("Walking_Backwards")].duration;
    float went = engine.get<Animator>(id).time - *before;
    went = went < 0.0f ? went + 1.0f : went;
    CHECK_NEAR(went, 6.0f / 60.0f / (length / 2.0f), 0.01f);
  });
}

// Entered with the game paused, the mix is there already: not the first clip of the list until time goes on
TEST_CASE(animator_blend_shows_its_mix_in_a_paused_game) {
  const std::string file = testing::tempDir("blend_paused") + "/moves.json";
  std::ofstream(file) << R"({"params": {"side": "float", "ahead": "float"}, "states": [{"name": "move", "blend": {
    "param": ["side", "ahead"], "clips": [{"clip": "Running_Strafe_Left", "at": [-2, 0]}, {"clip": "Idle", "at": [0, 0]}]}}],
    "layers": [{"name": "upper", "states": [{"name": "same", "blend": {
    "param": ["side", "ahead"], "clips": [{"clip": "Running_Strafe_Left", "at": [-2, 0]}, {"clip": "Idle", "at": [0, 0]}]}}]}]})";
  engine.time().setPaused(true);
  GameEntity knight = engine.create("Knight", Desc("models/knight/knight.glb"));
  knight.setAnimator(file);
  const Entity id = knight.id();
  steps.step(2, [&engine, id] {
    for (const Animator &playback :
         {engine.get<Animator>(id), engine.get<AnimationStateMachine>(id).layers[0].playback}) {
      CHECK_EQ(playback.blend.size(), size_t(1));
      CHECK_EQ(playback.clip, std::string("Idle"));
    }
  });
}

// More clips around the parameters than are mixed at a time, one the model has not, and nothing but those
TEST_CASE(animator_blend_of_many_clips_and_of_missing_ones_keeps_a_whole_pose) {
  auto jointsOf = [&engine](Entity id) {
    return engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(id);
  };
  const std::string dir = testing::tempDir("blend_missing");
  std::string ring;
  for (int i = 0; i < 12; ++i) { // all as far from the middle, all of one clip: the pose is that clip's
    const float angle = glm::radians(30.0f * static_cast<float>(i));
    ring += std::string(i ? "," : "") + R"({"clip": "Idle", "at": [)" + std::to_string(std::cos(angle)) + "," +
            std::to_string(std::sin(angle)) + "]}";
  }
  const auto write = [&dir](const char *name, const std::string &clips) {
    std::ofstream(dir + "/" + name) << R"({"params": {"x": "float", "y": "float"}, "states": [{"name": "s", "speed": 0,
      "blend": {"param": ["x", "y"], "clips": [)" +
                                           clips + "]}}]}";
  };
  write("one.json", R"({"clip": "Idle", "at": [0, 0]})");
  write("ring.json", ring);
  write("part.json", R"({"clip": "Idle", "at": [-1, 0]}, {"clip": "Nope", "at": [1, 0]})");
  write("none.json", R"({"clip": "Nope", "at": [-1, 0]}, {"clip": "Neither", "at": [1, 0]})");
  std::vector<Entity> ids;
  for (const char *name : {"one.json", "ring.json", "part.json", "none.json"}) {
    GameEntity knight = engine.create(name, Desc("models/knight/knight.glb"));
    knight.setAnimator(dir + "/" + name);
    ids.push_back(knight.id());
  }
  steps.step(3, [&engine, ids, jointsOf] {
    CHECK(engine.get<Animator>(ids[1]).blend.size() > 8);
    const auto *whole = jointsOf(ids[0]);
    CHECK(whole && !whole->empty());
    for (const Entity id : {ids[1], ids[2]}) {
      const auto *joints = jointsOf(id);
      CHECK(joints && whole && joints->size() == whole->size());
      float most = 0.0f;
      for (size_t i = 0; joints && whole && i < joints->size(); ++i)
        for (int column = 0; column < 4; ++column)
          most = std::max(most, glm::length((*joints)[i][column] - (*whole)[i][column]));
      CHECK_NEAR(most, 0.0f, 1e-3f);
    }
    if (const auto *rest = jointsOf(ids[3]))
      for (const glm::mat4 &joint : *rest)
        CHECK(std::isfinite(joint[3].x));
  });
}

// A speed worked out as 0/0: neither side of any clip of the blend, it looked for one before the first
TEST_CASE(animator_blend_by_a_parameter_that_is_not_a_number_plays_the_first_clip) {
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator("../tests/fixtures/animators/blend.json");
  const Entity id = entity.id();
  entity.setParam("speed", std::nanf(""));
  steps.step(3, [&engine, id]() { CHECK_EQ(engine.get<Animator>(id).clip, std::string("Sway")); });
}

TEST_CASE(animator_listener_hears_state_changes) {
  auto changes = std::make_shared<std::vector<std::string>>();
  engine.onAnimationStateChanged(
      [changes](const GameEntity &, const std::string &from, const std::string &to, const std::string &layer) {
        changes->push_back(from + ">" + to + "@" + layer);
      });
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  entity.trigger("hit");
  steps.step(4, [changes]() {
    CHECK_EQ(changes->size(), size_t(1));
    if (!changes->empty())
      CHECK_EQ((*changes)[0], std::string("idle>hurt@base"));
  });
}

TEST_CASE(animator_bad_files_do_not_crash) {
  const std::string dir = testing::tempDir("animator");
  {
    std::ofstream(dir + "/garbage.json") << "{ not json at all";
    std::ofstream(dir + "/empty_states.json") << R"({"states": []})";
    std::ofstream(dir + "/bad_blend.json")
        << R"({"states": [{"name": "a", "blend": {"param": "nope", "clips": [{"clip": "x"}]}}]})";
    std::ofstream(dir + "/bad_condition.json")
        << R"({"states": [{"name": "a", "clip": "x"}], "transitions": [{"to": "a", "when": [{"param": "ghost"}]}]})";
  }
  for (const char *name : {"garbage", "empty_states", "bad_blend", "bad_condition", "missing"}) {
    GameEntity entity = engine.create(name, Desc(kModel));
    entity.setAnimator(dir + "/" + name + ".json");
    CHECK(entity.valid());
    CHECK(entity.has("AnimationStateMachine"));
    CHECK_EQ(entity.animationState(), std::string());
    entity.setParam("anything", 1.0f); // kept: with no usable file there is nothing to check the name against
    entity.trigger("anything");
  }
  steps.step(5, [&engine]() { CHECK(engine.find("garbage").valid()); }); // the game went on
}

TEST_CASE(animator_scene_round_trip_keeps_path_and_params) {
  const std::string file = testing::tempDir("animator_scene") + "/scene.json";
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  entity.setParam("speed", 0.25f);
  entity.setParam("grounded", false);
  CHECK(testing::saveWholeScene(engine, file));
  entity.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(3, [&engine]() {
    GameEntity loaded = engine.find("Tentacle");
    CHECK(loaded.valid());
    CHECK(loaded.has("AnimationStateMachine"));
    CHECK_EQ(engine.get<AnimationStateMachine>(loaded.id()).path, kMachine);
    CHECK_NEAR(loaded.param("speed"), 0.25f, 1e-5f);
    CHECK_NEAR(loaded.param("grounded"), 0.0f, 1e-5f);
    CHECK_EQ(loaded.animationState(), std::string("idle")); // started in the default state
  });
}

TEST_CASE(animator_prefab_round_trip_and_instance_overrides) {
  const std::string dir = testing::tempDir("animator_prefab");
  const std::string prefab = dir + "/tentacle.json";
  const std::string scene = dir + "/scene.json";
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(kMachine);
  entity.setParam("speed", 0.25f);
  CHECK(engine.getSceneSerializer().applyInstance(entity.id(), prefab));
  entity.destroy();

  const Entity root = engine.getSceneSerializer().instantiate(prefab)[0];
  CHECK_EQ(engine.get<AnimationStateMachine>(root).path, kMachine);
  CHECK_NEAR(engine.get<AnimationStateMachine>(root).params["speed"], 0.25f, 1e-5f);
  // This instance's own value is an override of the prefab's, and survives in the scene
  engine.get<AnimationStateMachine>(root).params["speed"] = 0.4f;
  CHECK(testing::saveWholeScene(engine, scene));
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(2, [&engine]() {
    GameEntity loaded = engine.find("Tentacle");
    CHECK(loaded.valid());
    CHECK_EQ(engine.get<AnimationStateMachine>(loaded.id()).path, kMachine);
    CHECK_NEAR(loaded.param("speed"), 0.4f, 1e-5f);
  });
}

// A state's "time": the parameter is the clock
TEST_CASE(animator_time_by_a_parameter) {
  const std::string file = testing::tempDir("animator_time") + "/rungs.json";
  std::ofstream(file) << R"({"params": {"height": "float", "far": "float", "on": "bool"},
    "states": [{"name": "idle", "clip": "Sway"},
               {"name": "climb", "clip": "Twist", "time": "height", "speed": 5, "events": [{"name": "rung", "at": 0.5}]},
               {"name": "lever", "clip": "Twist", "time": "far", "loop": false}],
    "transitions": [{"from": "idle", "to": "climb", "fade": 0, "when": [{"param": "on"}]},
                    {"from": "climb", "to": "lever", "fade": 0, "when": [{"param": "on", "op": "false"}]},
                    {"from": "lever", "to": "idle", "fade": 0, "exitTime": 1}]})";
  GameEntity entity = engine.create("Tentacle", Desc(kModel));
  entity.setAnimator(file);
  const Entity id = entity.id();
  auto rungs = std::make_shared<int>(0);
  engine.onAnimationEvent([rungs](const GameEntity &, const AnimationEvent &event) { *rungs += event.name == "rung"; });
  const auto share = [&engine, id] {
    const MeshAnimation *animation =
        engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(id).meshHandle).getAnimation();
    return engine.get<Animator>(id).time / animation->clips[animation->findClip("Twist")].duration;
  };
  entity.setParam("height", 7.25f);
  entity.setParam("on", true);
  steps.step(10, [entity, share]() mutable {
    CHECK_EQ(entity.animationState(), std::string("climb"));
    CHECK_NEAR(share(), 0.25f, 1e-3f); // where it says from the start, and it stays there
    entity.setParam("height", 7.6f);
  });
  steps.step(3, [entity, share, rungs]() mutable {
    CHECK_NEAR(share(), 0.6f, 1e-3f);
    CHECK_EQ(*rungs, 1);
    entity.setParam("height", 7.4f); // back down over the same one
  });
  steps.step(3, [entity, share, rungs]() mutable {
    CHECK_NEAR(share(), 0.4f, 1e-3f);
    CHECK_EQ(*rungs, 2);
    entity.setParam("height", 6.95f); // round the loop by the shorter way
  });
  steps.step(3, [entity, share, rungs]() mutable {
    CHECK_NEAR(share(), 0.95f, 1e-3f);
    CHECK_EQ(*rungs, 2);
    entity.setParam("height", std::nanf(""));
  });
  steps.step(3, [entity, share]() mutable {
    CHECK_NEAR(share(), 0.95f, 1e-3f);
    entity.setParam("on", false);
    entity.setParam("far", 0.3f);
  });
  steps.step(3, [entity, share]() mutable {
    CHECK_EQ(entity.animationState(), std::string("lever"));
    CHECK_NEAR(share(), 0.3f, 1e-3f);
    entity.setParam("far", 0.0f); // its very end is no end for it
  });
  steps.step(3, [entity]() mutable { entity.setParam("far", 0.8f); });
  steps.step(3, [entity, share]() mutable {
    CHECK_NEAR(share(), 0.8f, 1e-3f);
    entity.setParam("far", 1.0f);
  });
  steps.step(3, [entity] { CHECK_EQ(entity.animationState(), std::string("idle")); }); // exitTime goes by it
}

TEST_CASE(animator_time_needs_a_float_parameter) {
  AnimationGraph graph;
  std::string error;
  const auto parses = [&](const char *text) {
    return AnimationGraph::parse(nlohmann::json::parse(text), graph, error);
  };
  CHECK(!parses(R"({"params": {"on": "bool"}, "states": [{"name": "a", "clip": "Sway", "time": "on"}]})"));
  CHECK(error.find("\"time\"") != std::string::npos);
  CHECK(!parses(R"({"states": [{"name": "a", "clip": "Sway", "time": "none"}]})"));
  CHECK(parses(R"({"params": {"at": "float"}, "states": [{"name": "a", "clip": "Sway", "time": "at"}]})"));
  CHECK_EQ(graph.base.states[0].timeParam, std::string("at"));
}

// What leaves a state whose "time" is a parameter goes by the clock again, and the pose it leaves stays as it was
TEST_CASE(animator_time_by_a_parameter_ends_with_its_state) {
  const std::string file = testing::tempDir("animator_time_end") + "/rungs.json";
  std::ofstream(file) << R"({"params": {"height": "float", "off": "bool"},
    "states": [{"name": "climb", "clip": "Twist", "time": "height"}, {"name": "idle", "clip": "Sway"}],
    "transitions": [{"from": "climb", "to": "idle", "fade": 0.5, "when": [{"param": "off"}]}]})";
  GameEntity left = engine.create("Left", Desc(kModel)), played = engine.create("Played", Desc(kModel)),
             same = engine.create("Same", Desc(kModel));
  for (GameEntity entity : {left, played, same})
    entity.setAnimator(file);
  steps.step(5, [left, played, same]() mutable {
    left.setParam("height", 0.4f); // a jump of the clip in the last frame of the state
    played.play("Sway", 0.0f);
    same.play("Twist", 0.0f);
  });
  steps.step(1, [left]() mutable { left.setParam("off", true); });
  auto from = std::make_shared<float>(0.0f);
  steps.step(1, [&engine, left, from] {
    const Animator &animator = engine.get<Animator>(left.id());
    CHECK_EQ(animator.fadeFrom, std::string("Twist"));
    CHECK_EQ(animator.fadeFromSpeed, 0.0f);
    CHECK_NEAR(animator.speed, 1.0f, 1e-5f);
    *from = animator.fadeFromTime;
  });
  steps.step(15, [&engine, left, played, same, from] {
    CHECK_NEAR(engine.get<Animator>(left.id()).fadeFromTime, *from, 1e-5f);
    for (const GameEntity &entity : {left, played, same}) {
      CHECK_NEAR(engine.get<Animator>(entity.id()).speed, 1.0f, 1e-5f);
      CHECK(engine.get<Animator>(entity.id()).time > 0.1f);
    }
  });
}
