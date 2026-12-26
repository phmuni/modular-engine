// Two characters in one animation (GameEntity::pair, docs/animation.md, "Paired animations"). The model is
// tests/fixtures/models/rootwalker.glb: its "Walk" moves the root 2 units along +Z in a second and "Spin" turns it 90
// degrees. The states of tests/fixtures/animators/paired.json: "strike" and "stand" last 2 seconds, "struck" 2.5.

#include "components/animator.h"
#include "components/characterController.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/animation/pairSystem.h"
#include "systems/app/timeSystem.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace {
const std::string kWalker = "../tests/fixtures/models/rootwalker.glb";
const std::string kMachine = "../tests/fixtures/animators/paired.json";

void makeFloor(Engine &engine) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
}

// A capsule with the animated model as its child, turned by `yaw`
GameEntity makeFighter(Engine &engine, const std::string &name, float x, float z, float yaw = 0.0f,
                       const std::string &machine = kMachine) {
  GameEntity body = engine.create(name, Desc().at(x, 0.9f, z).character());
  GameEntity model = engine.create(name + "Model", Desc(kWalker).at(x, 0, z));
  model.setParent(body);
  if (!machine.empty())
    model.setAnimator(machine);
  engine.get<Transform>(body.id()).rotation.y = yaw;
  return body;
}

float yawOf(Engine &engine, const GameEntity &entity) { return engine.get<Transform>(entity.id()).rotation.y; }

float apart(float a, float b) { return std::abs(std::remainder(a - b, 360.0f)); }

glm::vec3 between(const GameEntity &from, const GameEntity &to) {
  const glm::vec3 way = to.position() - from.position();
  return {way.x, 0.0f, way.z};
}

PairOptions states(const std::string &own, const std::string &targets) {
  PairOptions options;
  options.state = own;
  options.targetState = targets;
  return options;
}

struct Ended {
  std::string entity;
  bool otherThere, broken;
};

std::shared_ptr<std::vector<Ended>> listen(Engine &engine) {
  auto ended = std::make_shared<std::vector<Ended>>();
  engine.onPairEnded([ended](const GameEntity &entity, const GameEntity &other, bool broken) {
    ended->push_back({entity.name(), other.valid(), broken});
  });
  return ended;
}
} // namespace

TEST_CASE(pair_the_one_who_pairs_goes_to_its_place_and_both_begin_their_side) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0.4f, 1.6f, 25.0f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  steps.step(5, [attacker, victim]() mutable {
    PairOptions options = states("stand", "struck");
    options.offset = glm::vec3(0, 0, -1.2f);
    options.turn = 0.0f; // from behind
    CHECK(attacker.pair(victim, options));
    CHECK_EQ(attacker.pairedWith().id(), victim.id());
    CHECK_EQ(victim.pairedWith().id(), attacker.id());
    CHECK(!attacker.pair(victim, options)); // once
  });
  steps.step(4, [&engine, attacker]() { // on its way, not there at once
    CHECK(attacker.position().z < 1.58f);
    CHECK(attacker.position().z > 1.25f);
    CHECK(apart(yawOf(engine, attacker), 0.0f) > 5.0f);
  });
  steps.step(10, [&engine, attacker, victim]() {
    CHECK_NEAR(between(victim, attacker), glm::vec3(0, 0, 1.2f), 0.01f); // behind it: ahead is -z
    CHECK_NEAR(victim.position().x, 0.0f, 0.01f);                        // who is paired with stays
    CHECK_NEAR(victim.position().z, 0.0f, 0.01f);
    CHECK_NEAR(attacker.position().y, 0.9f, 0.05f);
    CHECK_NEAR(apart(yawOf(engine, attacker), 0.0f), 0.0f, 0.1f);
    CHECK_EQ(engine.find("AttackerModel").animationState(), std::string("stand"));
    CHECK_EQ(engine.find("VictimModel").animationState(), std::string("struck"));
  });
}

TEST_CASE(pair_face_to_face_whatever_way_the_target_faces) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.5f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0, 90.0f); // it faces -x
  steps.step(5, [attacker, victim]() mutable { CHECK(attacker.pair(victim, states("stand", "stand"))); });
  steps.step(20, [&engine, attacker, victim]() {
    CHECK_NEAR(between(victim, attacker), glm::vec3(-1, 0, 0), 0.01f);
    CHECK_NEAR(apart(yawOf(engine, attacker), -90.0f), 0.0f, 0.1f);
    CHECK_NEAR(apart(yawOf(engine, victim), 90.0f), 0.0f, 0.1f);
  });
}

TEST_CASE(pair_bring_target_moves_the_target_instead) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 1.0f, -1.6f, 60.0f);
  steps.step(5, [boss, player]() mutable {
    PairOptions options = states("stand", "stand");
    options.bringTarget = true;
    options.offset = glm::vec3(0.3f, 0, -1.4f);
    CHECK(boss.pair(player, options));
  });
  steps.step(20, [&engine, boss, player]() {
    CHECK_NEAR(boss.position().x, 0.0f, 0.01f);
    CHECK_NEAR(boss.position().z, 0.0f, 0.01f);
    CHECK_NEAR(between(boss, player), glm::vec3(0.3f, 0, -1.4f), 0.01f);
    CHECK_NEAR(apart(yawOf(engine, player), 180.0f), 0.0f, 0.1f);
  });
}

TEST_CASE(pair_nothing_else_moves_turns_or_lifts_them) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0, 180.0f);
  steps.step(5, [attacker, victim]() mutable { CHECK(attacker.pair(victim, states("stand", "stand"))); });
  for (int i = 0; i < 40; ++i)
    steps.step(1, [&engine, attacker, victim]() mutable { // what the scripts of both keep asking for
      for (GameEntity fighter : {attacker, victim}) {
        fighter.move(glm::vec3(4, 0, 4));
        fighter.jump(6);
        engine.get<Transform>(fighter.id()).rotation.y += 7.0f;
      }
    });
  steps.step(1, [&engine, attacker, victim]() {
    CHECK_NEAR(victim.position(), glm::vec3(0, 0.9f, 0), 0.05f);
    CHECK_NEAR(between(victim, attacker), glm::vec3(0, 0, 1), 0.01f);
    CHECK_NEAR(apart(yawOf(engine, victim), 180.0f), 0.0f, 0.1f);
    CHECK_NEAR(apart(yawOf(engine, attacker), 0.0f), 0.0f, 0.1f);
  });
}

TEST_CASE(pair_the_root_motion_of_who_stays_takes_both_along) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  auto start = std::make_shared<glm::vec3>();
  steps.step(5, [boss, player, start]() mutable {
    PairOptions options = states("strike", "struck");
    options.bringTarget = true;
    CHECK(boss.pair(player, options));
    *start = boss.position();
  });
  for (int i = 0; i < 80; ++i)
    steps.step(1, [i, boss, player]() {
      if (i > 12) // in every frame, not only in the end
        CHECK_NEAR(between(boss, player), glm::vec3(0, 0, -1), 0.02f);
    });
  steps.step(1, [boss, start]() { CHECK(boss.position().z - start->z > 1.0f); });
}

TEST_CASE(pair_a_turn_of_who_stays_swings_the_other_around_it) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f, 180.0f);
  steps.step(5, [boss, player]() mutable {
    PairOptions options = states("turning", "struck");
    options.bringTarget = true;
    CHECK(boss.pair(player, options));
  });
  steps.step(100, [&engine, boss, player]() {
    const float yaw = yawOf(engine, boss);
    CHECK(apart(yaw, 0.0f) > 45.0f);
    const float angle = glm::radians(yaw);
    CHECK_NEAR(between(boss, player), glm::vec3(-std::sin(angle), 0, -std::cos(angle)), 0.05f);
    CHECK_NEAR(apart(yawOf(engine, player), yaw + 180.0f), 0.0f, 0.1f);
  });
}

TEST_CASE(pair_without_hold_each_goes_where_its_own_root_motion_takes_it) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0, 180.0f);
  steps.step(5, [attacker, victim]() mutable {
    PairOptions options = states("strike", "struck");
    options.hold = false;
    CHECK(attacker.pair(victim, options));
  });
  steps.step(90, [attacker, victim]() {
    CHECK_NEAR(victim.position().z, 0.0f, 0.02f);
    CHECK(attacker.position().z > 1.8f); // its clip walks it away
    CHECK(attacker.pairedWith().valid());
  });
}

TEST_CASE(pair_they_do_not_push_each_other_and_do_again_after) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  steps.step(5, [attacker, victim]() mutable {
    PairOptions options = states("stand", "stand");
    options.offset = glm::vec3(0, 0, -0.3f); // less than their two radii
    CHECK(attacker.pair(victim, options));
  });
  steps.step(30, [attacker, victim]() mutable {
    CHECK_NEAR(glm::length(between(victim, attacker)), 0.3f, 0.01f);
    CHECK_NEAR(victim.position().z, 0.0f, 0.01f);
    attacker.stopPair();
    attacker.teleport(glm::vec3(0, 0.9f, 3));
  });
  steps.step(1, []() {});
  for (int i = 0; i < 90; ++i)
    steps.step(1, [attacker]() mutable { attacker.move(glm::vec3(0, 0, -2)); });
  steps.step(1, [attacker, victim]() { CHECK(glm::length(between(victim, attacker)) > 0.6f); });
}

TEST_CASE(pair_a_wall_keeps_them_from_their_place) {
  makeFloor(engine);
  engine.create("Wall", Desc("box").at(0, 1.5f, 1.3f).size(10, 3, 1).body(BodyType::Static)); // its face is at z = 0.8
  GameEntity attacker = makeFighter(engine, "Attacker", 1.0f, 0);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  steps.step(5, [attacker, victim]() mutable {
    PairOptions options = states("stand", "stand");
    options.turn = 0.0f;
    options.offset = glm::vec3(0, 0, -1.2f); // its place is inside the wall
    CHECK(attacker.pair(victim, options));
  });
  steps.step(40, [attacker]() {
    CHECK(attacker.position().z < 0.5f);
    CHECK(attacker.pairedWith().valid()); // near enough: it goes on
  });
}

TEST_CASE(pair_ends_with_the_state_of_either_and_both_are_told) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto ended = listen(engine);
  steps.step(5, [attacker, victim]() mutable { CHECK(attacker.pair(victim, states("stand", "struck"))); });
  steps.step(110, [ended]() { CHECK(ended->empty()); });
  steps.step(20, [&engine, ended, attacker]() mutable { // "stand" was over after two seconds
    CHECK_EQ(ended->size(), size_t(2));
    CHECK(!(*ended)[0].broken && !(*ended)[1].broken);
    CHECK((*ended)[0].otherThere && (*ended)[1].otherThere);
    CHECK((*ended)[0].entity != (*ended)[1].entity);
    CHECK(!attacker.pairedWith().valid());
    CHECK_EQ(engine.find("VictimModel").animationState(), std::string("struck")); // its own goes on
    attacker.move(glm::vec3(3, 0, 0));
  });
  steps.step(20, [attacker]() { CHECK(attacker.position().x > 0.5f); }); // free again
}

TEST_CASE(pair_clips_play_from_their_start_and_end_it_too) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f, 0, "");
  GameEntity victim = makeFighter(engine, "Victim", 0, 0, 0, "");
  auto ended = listen(engine);
  engine.find("AttackerModel").play("Walk", 0.0f, true); // the same clip: it starts over
  steps.step(30, [attacker, victim]() mutable {
    PairOptions options;
    options.clip = "Walk";
    options.targetClip = "Idle";
    CHECK(attacker.pair(victim, options));
  });
  steps.step(50, [ended]() { CHECK(ended->empty()); });
  steps.step(20, [ended]() {
    CHECK_EQ(ended->size(), size_t(2));
    CHECK(!(*ended)[0].broken);
  });
}

TEST_CASE(pair_is_broken_off_by_stop_a_teleport_and_a_destroyed_one) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto ended = listen(engine);
  const auto pairAgain = [attacker, victim, ended]() mutable {
    ended->clear();
    CHECK(attacker.pair(victim, states("stand", "stand")));
  };
  const auto bothTold = [ended]() {
    CHECK_EQ(ended->size(), size_t(2));
    CHECK((*ended)[0].broken && (*ended)[1].broken);
  };
  steps.step(5, pairAgain);
  steps.step(10, [victim]() mutable { victim.stopPair(); }); // either may
  steps.step(2, bothTold);
  steps.step(1, pairAgain);
  steps.step(15, [victim]() mutable { victim.teleport(glm::vec3(20, 0.9f, 0)); });
  steps.step(3, bothTold);
  steps.step(1, [attacker, victim]() mutable {
    CHECK_NEAR(victim.position().x, 20.0f, 0.1f); // and nobody was dragged along
    CHECK(attacker.position().x < 2.0f);
    victim.teleport(glm::vec3(0, 0.9f, 0));
  });
  steps.step(3, pairAgain);
  steps.step(10, [victim]() mutable { victim.destroy(); });
  steps.step(3, [ended, attacker]() mutable {
    CHECK_EQ(ended->size(), size_t(1)); // the one that is left
    CHECK_EQ((*ended)[0].entity, std::string("Attacker"));
    CHECK((*ended)[0].broken);
    CHECK(!(*ended)[0].otherThere);
    CHECK(!attacker.pairedWith().valid());
    attacker.move(glm::vec3(3, 0, 0));
  });
  steps.step(20, [attacker]() { CHECK(attacker.position().x > 0.5f); });
}

TEST_CASE(pair_is_refused_for_what_cannot_be) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  GameEntity third = makeFighter(engine, "Third", 1.2f, 0);
  steps.step(5, [&engine, attacker, victim, third]() mutable {
    CHECK(!attacker.pair(attacker));
    CHECK(!attacker.pair(engine.find("AttackerModel")));
    CHECK(!attacker.pair(GameEntity()));
    CHECK(!GameEntity().pair(attacker));
    CHECK(!attacker.pair(victim, states("nowhere", "")));
    CHECK(!attacker.pair(victim, states("", "nowhere")));
    PairOptions options;
    options.clip = "Nothing";
    CHECK(!attacker.pair(victim, options));
    options = PairOptions();
    options.offset = glm::vec3(std::nanf(""), 0, 0);
    CHECK(!attacker.pair(victim, options));
    options = PairOptions();
    options.bone = "NoSuchBone";
    CHECK(!attacker.pair(victim, options));
    CHECK(!attacker.pairedWith().valid());
    CHECK_EQ(engine.find("VictimModel").animationState(), std::string("idle")); // nothing began

    CHECK(attacker.pair(victim, states("stand", "stand")));
    CHECK(!third.pair(victim, states("stand", "stand"))); // taken
    CHECK(!victim.pair(third, states("stand", "stand")));
  });
}

TEST_CASE(pair_asked_of_the_models_moves_their_characters) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.6f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  steps.step(5, [&engine, attacker]() {
    CHECK(engine.find("AttackerModel").pair(engine.find("VictimModel"), states("stand", "stand")));
    CHECK_EQ(attacker.pairedWith().name(), std::string("VictimModel")); // as it was given
  });
  steps.step(20, [attacker, victim]() { CHECK_NEAR(glm::length(between(victim, attacker)), 1.0f, 0.01f); });
}

TEST_CASE(pair_without_characters_it_places_the_entities) {
  GameEntity attacker = engine.create("Attacker", Desc("box").at(0, 0, 3));
  GameEntity victim = engine.create("Victim", Desc("box").at(0, 0, 0));
  steps.step(2, [attacker, victim]() mutable { CHECK(attacker.pair(victim)); });
  steps.step(20, [attacker]() mutable {
    CHECK_NEAR(attacker.position(), glm::vec3(0, 0, -1), 0.001f);
    CHECK(attacker.pairedWith().valid()); // nothing plays: until it is stopped
    attacker.stopPair();
    CHECK(!attacker.pairedWith().valid());
  });
}

TEST_CASE(pair_a_listener_may_begin_the_next_one) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto count = std::make_shared<int>(0);
  engine.onPairEnded([count, attacker, victim](const GameEntity &entity, const GameEntity &, bool) mutable {
    if (entity.name() == "Attacker" && ++*count == 1)
      CHECK(attacker.pair(victim, states("stand", "stand")));
  });
  steps.step(5, [attacker, victim]() mutable { CHECK(attacker.pair(victim, states("stand", "stand"))); });
  steps.step(150, [count, attacker]() {
    CHECK_EQ(*count, 1);
    CHECK(attacker.pairedWith().valid());
  });
}

TEST_CASE(pair_holds_in_uneven_frames_with_interpolation) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  engine.physics().setInterpolation(true);
  steps.step(20, [boss, player]() mutable {
    PairOptions options = states("strike", "struck");
    options.bringTarget = true;
    CHECK(boss.pair(player, options));
  });
  for (int i = 0; i < 160; ++i)
    steps.step(1, [&engine, i, boss, player]() {
      engine.getSystemManager().getSystem<TimeSystem>().setFixedStep(i % 2 ? 0.0045f : 0.0094f);
      if (i > 40)
        CHECK_NEAR(between(boss, player), glm::vec3(0, 0, -1), 0.03f);
    });
  steps.step(1, [boss]() { CHECK(boss.pairedWith().valid()); });
}

TEST_CASE(pair_is_broken_off_when_one_goes_limp) {
  makeFloor(engine);
  const auto knight = [&engine](const std::string &name, float z) {
    GameEntity body = engine.create(name, Desc().at(0, 0.95f, z).character());
    GameEntity model = engine.create(name + "Model", Desc("models/knight/knight.glb").at(0, 0.05f, z).size(0.8f));
    model.setParent(body);
    return body;
  };
  GameEntity attacker = knight("Attacker", 1.2f), victim = knight("Victim", 0);
  auto ended = listen(engine);
  steps.step(5, [attacker, victim]() mutable {
    PairOptions options;
    options.clip = "1H_Melee_Attack_Chop";
    options.targetClip = "Hit_A";
    CHECK(attacker.pair(victim, options));
  });
  steps.step(15, [ended, victim]() mutable {
    CHECK(ended->empty());
    CHECK(victim.ragdoll(true));
  });
  steps.step(3, [ended, attacker, victim]() mutable {
    CHECK_EQ(ended->size(), size_t(2));
    CHECK((*ended)[0].broken);
    CHECK(!attacker.pair(victim)); // not with a limp one
  });
}

TEST_CASE(pair_is_forgotten_when_the_entities_are_put_back) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto ended = listen(engine);
  steps.step(5, [&engine, attacker, victim]() mutable {
    CHECK(attacker.pair(victim, states("stand", "stand")));
    engine.getSystemManager().getSystem<PairSystem>().reset(); // what Stop does
    CHECK(!attacker.pairedWith().valid());
  });
  steps.step(5, [ended]() { CHECK(ended->empty()); });
}

// Whichever of the two, however far, and at any moment: it goes where it was sent, facing as asked
TEST_CASE(pair_a_teleport_goes_alone_and_keeps_its_rotation) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.2f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto ended = listen(engine);
  auto begin = [attacker, victim, ended](float blend, bool hold) mutable {
    attacker.stopPair();
    attacker.teleport(glm::vec3(0, 0.9f, 1.2f));
    victim.teleport(glm::vec3(0, 0.9f, 0));
    PairOptions options = states("stand", "stand");
    options.blend = blend;
    options.hold = hold;
    CHECK(attacker.pair(victim, options));
  };
  auto send = [attacker](const glm::vec3 &to) mutable {
    TeleportOptions options;
    options.rotation = glm::vec3(0, 70, 0);
    attacker.teleport(to, options);
  };
  const auto isThere = [&engine, attacker, ended](const glm::vec3 &place) {
    CHECK_NEAR(attacker.position(), place, 0.05f);
    CHECK_NEAR(apart(yawOf(engine, attacker), 70.0f), 0.0f, 0.1f);
    CHECK(!attacker.pairedWith().valid());
    CHECK(ended->size() >= 2 && ended->back().broken);
  };
  const glm::vec3 nearby(0.8f, 0.9f, 1.4f), far(15, 0.9f, 3);
  steps.step(5, [begin]() mutable { begin(0.1f, true); });
  steps.step(20, [send, nearby]() mutable { send(nearby); });
  steps.step(10, [isThere, nearby]() { isThere(nearby); });
  steps.step(1, [begin]() mutable { begin(0.5f, true); });
  steps.step(5, [send, far]() mutable { send(far); }); // on its way
  steps.step(10, [isThere, far]() { isThere(far); });
  steps.step(1, [begin]() mutable { begin(0.1f, false); });
  steps.step(30, [send, far]() mutable { send(far); });
  steps.step(10, [isThere, far]() { isThere(far); });
}

TEST_CASE(pair_without_blend_they_are_in_place_at_once) {
  makeFloor(engine);
  engine.physics().setInterpolation(true);
  GameEntity attacker = makeFighter(engine, "Attacker", 1.0f, 2.5f, 40.0f); // farther than what breaks a pair
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto begin = [attacker, victim](bool hold) mutable {
    PairOptions options = states("stand", "stand");
    options.turn = 0.0f;
    options.blend = 0.0f;
    options.hold = hold;
    CHECK(attacker.pair(victim, options));
  };
  const auto inPlace = [&engine, attacker, victim]() {
    CHECK(attacker.pairedWith().valid());
    CHECK_NEAR(between(victim, attacker), glm::vec3(0, 0, 1), 0.02f);
    CHECK_NEAR(apart(yawOf(engine, attacker), 0.0f), 0.0f, 0.1f);
  };
  steps.step(5, [begin]() mutable { begin(true); });
  steps.step(4, inPlace);
  steps.step(1, [&engine, attacker]() mutable {
    attacker.teleport(glm::vec3(1.0f, 0.9f, 2.5f));
    engine.getSystemManager().getSystem<TimeSystem>().setFixedStep(0.004f); // less than a step of physics
  });
  steps.step(5, [begin]() mutable { begin(false); });
  steps.step(40, inPlace);
}

TEST_CASE(pair_in_a_paused_game_it_waits) {
  makeFloor(engine);
  GameEntity attacker = makeFighter(engine, "Attacker", 0, 1.6f);
  GameEntity victim = makeFighter(engine, "Victim", 0, 0);
  auto ended = listen(engine);
  steps.step(5, [&engine]() { engine.time().setScale(0.0f); }); // from the next frame on
  steps.step(1, [attacker, victim]() mutable { CHECK(attacker.pair(victim, states("stand", "stand"))); });
  steps.step(150, [attacker, ended]() { // longer than the animations
    CHECK(attacker.pairedWith().valid());
    CHECK_NEAR(attacker.position().z, 1.6f, 0.01f);
    CHECK(ended->empty());
  });
  steps.step(1, [victim]() mutable { victim.destroy(); });
  steps.step(3, [&engine, attacker, ended]() mutable {
    CHECK_EQ(ended->size(), size_t(1));
    CHECK((*ended)[0].broken);
    engine.time().setScale(1.0f);
    attacker.move(glm::vec3(3, 0, 0));
  });
  steps.step(20, [attacker]() { CHECK(attacker.position().x > 0.5f); });
}

// "lifting" takes the root bone 1 along X and 2 up, in two seconds
TEST_CASE(pair_held_by_a_bone_it_goes_up_with_it_and_falls_when_let_go) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  steps.step(5, [boss, player]() mutable {
    PairOptions options = states("lifting", "struck");
    options.bringTarget = true;
    options.bone = "Root";
    options.offset = glm::vec3(0, 1.0f, 0);
    CHECK(boss.pair(player, options));
  });
  auto last = std::make_shared<float>(0.0f);
  for (int i = 0; i < 90; ++i)
    steps.step(1, [&engine, i, last, boss, player]() {
      const float part = engine.get<Animator>(engine.find("BossModel").id()).time; // of the clip, a second long
      if (i > 15) {
        CHECK_NEAR(player.position(), boss.position() + glm::vec3(part, 2 * part + 0.1f, 0), 0.06f); // its middle
        CHECK(player.position().y > *last);
        CHECK(!player.onGround());
      }
      *last = player.position().y;
    });
  steps.step(1, [boss, player]() mutable {
    CHECK(player.position().y > 2.0f);
    CHECK_NEAR(boss.position(), glm::vec3(0, 0.9f, 0), 0.05f);
    player.stopPair();
  });
  steps.step(25, [player, last]() { CHECK(player.position().y < *last - 0.2f); }); // gravity has it again
  steps.step(80, [player]() {
    CHECK_NEAR(player.position().y, 0.9f, 0.05f);
    CHECK(player.onGround());
  });
}

TEST_CASE(pair_an_offset_with_a_height_holds_it_over_the_ground) {
  makeFloor(engine);
  GameEntity boss = engine.create("Boss", Desc().at(0, 1.8f, 0).character());
  engine.get<CharacterController>(boss.id()).height = 3.6f; // of another size: the height is between their feet
  GameEntity player = makeFighter(engine, "Player", 0, -1.5f);
  steps.step(5, [boss, player]() mutable {
    PairOptions options;
    options.bringTarget = true;
    options.offset = glm::vec3(0, 1.0f, -1.2f);
    CHECK(boss.pair(player, options));
  });
  steps.step(40, [boss, player]() {
    CHECK_NEAR(player.position(), glm::vec3(0, 1.9f, -1.2f), 0.05f);
    CHECK_NEAR(boss.position(), glm::vec3(0, 1.8f, 0), 0.05f);
  });
}

TEST_CASE(pair_a_ceiling_takes_it_out_of_the_hand) {
  makeFloor(engine);
  engine.create("Ceiling", Desc("box").at(0, 3.0f, 0).size(10, 1, 10).body(BodyType::Static)); // from 2.5 up
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  auto ended = listen(engine);
  steps.step(5, [boss, player]() mutable {
    PairOptions options;
    options.bringTarget = true;
    options.blend = 0.5f;
    options.offset = glm::vec3(0, 4.0f, -1);
    CHECK(boss.pair(player, options));
  });
  steps.step(60, [player, ended]() {
    CHECK(player.position().y < 1.7f);
    CHECK_EQ(ended->size(), size_t(2));
    CHECK((*ended)[0].broken);
  });
  steps.step(60, [player]() { // it was pressed against it, but falls as from rest
    CHECK_NEAR(player.position().y, 0.9f, 0.05f);
    CHECK(player.onGround());
  });
}

// "hoisting" takes the bone up 4 units a second. Let go, it goes on up at that, however long the frames are.
static void letGoWhileRising(Engine &engine, testing::Steps &steps, float frame) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  steps.step(5, [&engine, boss, player, frame]() mutable {
    engine.getSystemManager().getSystem<TimeSystem>().setFixedStep(frame);
    PairOptions options = states("hoisting", "struck");
    options.bringTarget = true;
    options.bone = "Root";
    options.offset = glm::vec3(0, 1.0f, 0);
    options.blend = 0.05f;
    CHECK(boss.pair(player, options));
  });
  steps.step(static_cast<int>(std::lround(0.3f / frame)), [player]() mutable { player.stopPair(); });
  steps.step(1,
             [&engine, player]() { CHECK_NEAR(engine.get<CharacterController>(player.id()).velocity.y, 3.8f, 0.35f); });
}

TEST_CASE(pair_let_go_it_keeps_the_speed_it_went_up_at_30_frames_a_second) {
  letGoWhileRising(engine, steps, 1.0f / 30.0f);
}

TEST_CASE(pair_let_go_it_keeps_the_speed_it_went_up_at_60_frames_a_second) {
  letGoWhileRising(engine, steps, 1.0f / 60.0f);
}

TEST_CASE(pair_is_broken_off_when_the_model_that_holds_it_goes) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  auto ended = listen(engine);
  steps.step(5, [boss, player]() mutable {
    PairOptions options;
    options.bringTarget = true;
    options.bone = "Root";
    options.offset = glm::vec3(0, 2.0f, 0);
    CHECK(boss.pair(player, options));
  });
  steps.step(20, [&engine, player]() {
    CHECK(player.position().y > 1.8f);
    engine.find("BossModel").destroy(); // the character stays
  });
  steps.step(3, [ended]() {
    CHECK_EQ(ended->size(), size_t(2));
    CHECK((*ended)[0].broken);
  });
  steps.step(60, [player]() { CHECK(player.onGround()); });
}

TEST_CASE(pair_by_a_bone_without_hold_it_is_brought_there_and_let_go) {
  makeFloor(engine);
  GameEntity boss = makeFighter(engine, "Boss", 0, 0);
  GameEntity player = makeFighter(engine, "Player", 0, -1.2f);
  auto highest = std::make_shared<float>(0.0f);
  steps.step(5, [boss, player]() mutable {
    PairOptions options;
    options.bringTarget = true;
    options.bone = "Root";
    options.offset = glm::vec3(0, 2.5f, 0);
    options.hold = false;
    CHECK(boss.pair(player, options));
  });
  for (int i = 0; i < 80; ++i)
    steps.step(1, [player, highest]() { *highest = std::max(*highest, player.position().y); });
  steps.step(1, [player, highest]() {
    CHECK_NEAR(*highest, 2.5f, 0.06f);
    CHECK(player.onGround());
    CHECK(player.pairedWith().valid());
  });
}
