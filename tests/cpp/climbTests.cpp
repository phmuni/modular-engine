// Ladders climbed at the game's word (GameEntity::climb): a character with no NavAgent on a Climb NavLink.

#include "components/characterController.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/physics/physicsSystem.h"
#include "systems/scene/navigationSystem.h"
#include "testing.h"
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr float kMiddle = 0.9f; // of a character, above its feet

// Ground, a platform 3 high whose edge is at x = 0.5, and a ladder in front of it: its foot at x = 0, its top at 1
GameEntity ladderScene(Engine &engine) {
  engine.create("Ground", Desc("box").at(0, -0.5f, 0).size(30, 1, 10).body(BodyType::Static));
  engine.create("Platform", Desc("box").at(5.5f, 1.5f, 0).size(10, 3, 10).body(BodyType::Static));
  GameEntity ladder = engine.create("Ladder", Desc().at(0, 0, 0));
  NavLink link;
  link.type = NavLinkType::Climb;
  link.to = glm::vec3(1, 3, 0);
  ladder.setNavLink(link);
  return ladder;
}

GameEntity hero(Engine &engine, const glm::vec3 &feet, const char *name = "Hero") {
  return engine.create(name, Desc().at(feet.x, feet.y + kMiddle, feet.z).character());
}

glm::vec3 feetOf(const GameEntity &entity) { return entity.position() - glm::vec3(0, kMiddle, 0); }
bool grounded(Engine &engine, const GameEntity &entity) {
  return engine.tryGet<CharacterController>(entity.id())->onGround;
}

using Events = std::shared_ptr<std::vector<std::string>>;
Events watch(Engine &engine) {
  auto events = std::make_shared<std::vector<std::string>>();
  engine.onNavLink([events](const GameEntity &who, const GameEntity &link, bool started) {
    events->push_back(who.name() + (started ? " on " : " off ") + link.name());
  });
  return events;
}
} // namespace

TEST_CASE(climb_way_goes_up_and_over_the_edge) {
  NavLink link;
  link.type = NavLinkType::Climb;
  const glm::vec3 low(0), high(1, 3, 0);
  const LadderWay ladder(link, low, high);
  CHECK_NEAR(ladder.climb, 3.0f, 1e-4f);
  CHECK_NEAR(ladder.length, 4.0f, 1e-4f);
  CHECK_NEAR(ladder.at(1.5f), glm::vec3(0, 1.5f, 0), 1e-4f);
  CHECK_NEAR(ladder.at(3.5f), glm::vec3(0.5f, 3, 0), 1e-4f);
  CHECK_NEAR(ladder.nearest(glm::vec3(-0.4f, 1, 0.2f)), 1.0f, 1e-4f);
  CHECK_NEAR(ladder.nearest(glm::vec3(0.7f, 3.1f, 0)), 3.7f, 1e-4f);
  CHECK_NEAR(ladder.nearest(glm::vec3(5, 3, 0)), 4.0f, 1e-4f);
  // From the top down it is the same way, backwards
  for (const float part : {0.0f, 0.2f, 0.6f, 1.0f})
    CHECK_NEAR(navLinkPoint(link, high, low, part), navLinkPoint(link, low, high, 1.0f - part), 1e-4f);
  // Farther apart than the ledge, it leans; straight up, there is no edge to go over
  const LadderWay leaning(link, low, glm::vec3(3, 3, 0));
  CHECK_NEAR(leaning.edge, glm::vec3(2, 3, 0), 1e-4f);
  const LadderWay straight(link, low, glm::vec3(0, 3, 0));
  CHECK_NEAR(straight.length, straight.climb, 1e-5f);
  CHECK_NEAR(straight.at(3.0f), glm::vec3(0, 3, 0), 1e-4f);
  const LadderWay nothing(link, low, low);
  CHECK_NEAR(nothing.at(1.0f), low, 1e-5f);
  CHECK_NEAR(nothing.nearest(high), 0.0f, 1e-5f);
}

TEST_CASE(climb_up_and_down_with_no_map_and_no_agent) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.8f, 0, 0.3f));
  const Events events = watch(engine);
  steps.step(5, [player, ladder]() mutable {
    CHECK(!player.climbing());
    CHECK(player.climb(ladder));
    CHECK(!player.climb(ladder)); // it is on it
    CHECK(player.navLink() == ladder);
    CHECK(player.climbing()->over);   // getting on
    player.move(glm::vec3(-3, 0, 0)); // of no use there
  });
  steps.seconds(1, [&engine, player, events]() mutable { // hangs at its foot, facing it
    CHECK_EQ(events->size(), size_t(1));
    CHECK_EQ(events->front(), std::string("Hero on Ladder"));
    CHECK_NEAR(feetOf(player), glm::vec3(0, 0, 0), 0.01f);
    CHECK_NEAR(player.forward(), glm::vec3(1, 0, 0), 0.01f);
    CHECK(!grounded(engine, player));
    CHECK(!player.climbing()->over);
    CHECK_NEAR(player.climbing()->length, 3.0f, 1e-3f);
    player.setClimbSpeed(1.5f);
  });
  steps.seconds(1, [player]() mutable {
    CHECK_NEAR(player.climbing()->height, 1.5f, 0.1f);
    CHECK_NEAR(player.climbing()->speed, 1.5f, 1e-2f);
    CHECK_NEAR(feetOf(player).x, 0.0f, 0.01f);
    player.setClimbSpeed(0);
  });
  steps.seconds(1, [player]() mutable { // gravity has no say
    CHECK_NEAR(player.climbing()->height, 1.5f, 0.1f);
    CHECK_EQ(player.climbing()->speed, 0.0f);
    player.setClimbSpeed(2);
  });
  steps.until([player] { return player.climbing()->over; }, "it goes over the edge", 200,
              [player]() mutable { player.setClimbSpeed(0); }); // it does the rest by itself
  steps.until([player] { return !player.climbing(); }, "it is up", 200,
              [player]() mutable {
                CHECK(!player.navLink().valid());
                player.move(glm::vec3(0));
              });
  steps.step(10, [&engine, player, ladder, events]() mutable {
    CHECK_EQ(events->back(), std::string("Hero off Ladder"));
    CHECK_NEAR(feetOf(player), glm::vec3(1, 3, 0), 0.1f);
    CHECK(grounded(engine, player));
    CHECK(player.climb(ladder)); // and down again: over the edge by itself, then it waits
  });
  steps.seconds(2, [player]() mutable {
    CHECK_NEAR(player.climbing()->height, 3.0f, 0.02f);
    CHECK_NEAR(player.forward(), glm::vec3(1, 0, 0), 0.01f); // still toward the ladder
    player.setClimbSpeed(-3);
  });
  steps.until([player] { return !player.climbing(); }, "it is down", 200);
  steps.step(10, [&engine, player, events] {
    CHECK_EQ(events->size(), size_t(4));
    CHECK_NEAR(feetOf(player), glm::vec3(0, 0, 0), 0.05f);
    CHECK(grounded(engine, player));
  });
}

TEST_CASE(climb_turns_back_at_the_edge) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(1, 3, 0));
  steps.step(5, [player, ladder]() mutable { CHECK(player.climb(ladder)); });
  steps.step(10, [player]() mutable {
    CHECK(feetOf(player).x < 0.9f);
    player.setClimbSpeed(1); // it thought better of it
  });
  steps.until([player] { return !player.climbing(); }, "it is on the platform again", 100,
              [player] { CHECK_NEAR(feetOf(player), glm::vec3(1, 3, 0), 0.05f); });
}

TEST_CASE(climb_grabbed_in_a_fall_let_go_and_leapt_off) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.5f, 2.6f, 0));
  steps.step(6, [player, ladder]() mutable { CHECK(player.climb(ladder)); });
  steps.seconds(1, [&engine, player]() mutable {
    CHECK(player.climbing()->height > 1.8f);
    CHECK_NEAR(feetOf(player).x, 0.0f, 0.01f);
    CHECK(player.finishNavLink());
    CHECK(!player.finishNavLink());
    CHECK(!grounded(engine, player));
  });
  steps.until([&engine, player] { return grounded(engine, player); }, "it fell", 120,
              [player, ladder]() mutable {
                CHECK_NEAR(feetOf(player).y, 0.0f, 0.05f);
                CHECK(player.climb(ladder));
                player.setClimbSpeed(3);
              });
  auto from = std::make_shared<float>(0.0f);
  steps.until([player] { return player.climbing()->height > 1.5f; }, "it is halfway", 120,
              [player, from]() mutable {
                *from = feetOf(player).y;
                player.jump(4);
                player.move(glm::vec3(-3, 0, 0));
              });
  steps.step(12, [player, from] { // up and away
    CHECK(!player.climbing());
    CHECK(feetOf(player).y > *from + 0.3f);
    CHECK(feetOf(player).x < -0.3f);
  });
}

TEST_CASE(climb_refuses_what_it_cannot_do) {
  GameEntity ladder = ladderScene(engine);
  GameEntity gap = engine.create("Gap", Desc().at(-8, 0, 0));
  gap.setNavLink(NavLink());
  GameEntity player = hero(engine, glm::vec3(-3, 0, 0));
  GameEntity other = hero(engine, glm::vec3(-3, 0, 2), "Other");
  GameEntity agent = engine.create("Agent", Desc().at(-0.5f, kMiddle, 1).character().agent(NavAgent()));
  steps.step(5, [&engine, player, other, agent, ladder, gap]() mutable {
    CHECK(!player.climb(ladder)); // too far
    CHECK(player.climb(ladder, 3.5f));
    CHECK(player.finishNavLink());
    player.teleport(glm::vec3(-0.5f, kMiddle, 0));
    CHECK(!player.climb(player));
    CHECK(!player.climb(GameEntity()));
    CHECK(!agent.climb(ladder)); // it goes over links on its own
    NavLink *link = engine.tryGet<NavLink>(ladder.id());
    link->enabled = false;
    CHECK(!player.climb(ladder));
    link->enabled = true;
    link->bidirectional = false;
    CHECK(player.climb(ladder));
    CHECK(player.finishNavLink());
    player.teleport(glm::vec3(1, 3 + kMiddle, 0));
    CHECK(!player.climb(ladder)); // only up
    link->bidirectional = true;
    CHECK(player.pair(other));
    CHECK(!player.climb(ladder));
    player.stopPair();
    CHECK(player.climb(ladder));
    CHECK(!player.pair(other));
    CHECK(player.finishNavLink());
    player.teleport(glm::vec3(-8, kMiddle, 0));
    CHECK(!player.climb(gap)); // no ladder
    engine.getSystemManager().getSystem<PhysicsSystem>().setCharacterEnabled(player.id(), false);
    player.teleport(glm::vec3(-0.5f, kMiddle, 0));
    CHECK(!player.climb(ladder)); // limp
  });
}

// Whatever takes it off the ladder leaves it to gravity again
TEST_CASE(climb_ends_with_the_ladder_a_teleport_or_a_ragdoll) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.5f, 0, 0));
  const Events events = watch(engine);
  auto getOn = [&steps, player, ladder] {
    steps.step(3, [player, ladder]() mutable {
      player.teleport(glm::vec3(-0.5f, kMiddle, 0));
      CHECK(player.climb(ladder));
      player.setClimbSpeed(4);
    });
    steps.until([player] { return player.climbing()->height > 1.5f; }, "it is halfway", 120);
  };
  auto falls = [&engine, &steps, player] {
    steps.step(2, [player] { CHECK(!player.climbing()); });
    steps.until([&engine, player] { return grounded(engine, player); }, "it lands", 120);
  };
  getOn();
  steps.step(1, [player]() mutable { player.teleport(glm::vec3(-5, 2, 0)); });
  falls();
  getOn();
  steps.step(1, [player]() mutable { player.setPosition(glm::vec3(-5, 2, 0)); });
  falls();
  getOn();
  steps.step(1, [&engine, ladder] { engine.tryGet<NavLink>(ladder.id())->enabled = false; });
  falls();
  steps.step(1, [&engine, ladder] { engine.tryGet<NavLink>(ladder.id())->enabled = true; });
  getOn();
  auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
  steps.step(1, [&physics, player] { physics.setCharacterEnabled(player.id(), false); });
  steps.step(2, [&physics, player] {
    CHECK(!player.climbing());
    physics.setCharacterEnabled(player.id(), true);
  });
  falls();
  getOn();
  steps.step(1, [ladder]() mutable { ladder.destroy(); });
  falls();
  steps.step(1, [events] { CHECK_EQ(events->size(), size_t(10)); });
}

TEST_CASE(climb_follows_a_ladder_that_moves) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.3f, 0, 0));
  steps.step(3, [player, ladder]() mutable {
    CHECK(player.climb(ladder));
    player.setClimbSpeed(2);
  });
  steps.until([player] { return player.climbing()->height > 1.0f; }, "it is on its way", 120,
              [player]() mutable { player.setClimbSpeed(0); });
  for (int i = 0; i < 60; ++i)
    steps.step(1, [ladder]() mutable { ladder.setPosition(ladder.position() + glm::vec3(0, 0, 0.05f)); });
  steps.step(2, [player] {
    CHECK(player.climbing().has_value());
    CHECK_NEAR(feetOf(player).z, 3.0f, 0.06f);
    CHECK_NEAR(player.climbing()->height, 1.0f, 0.1f);
  });
}

TEST_CASE(climb_one_does_not_go_through_another) {
  GameEntity ladder = ladderScene(engine);
  GameEntity upper = hero(engine, glm::vec3(1, 3, 0), "Upper");
  GameEntity lower = hero(engine, glm::vec3(-0.5f, 0, 0), "Lower");
  steps.step(3, [upper, ladder]() mutable { CHECK(upper.climb(ladder)); });
  steps.until([upper] { return !upper.climbing()->over; }, "it hangs at the top", 200,
              [lower, ladder]() mutable {
                CHECK(lower.climb(ladder));
                lower.setClimbSpeed(2);
              });
  steps.seconds(2, [upper, lower]() mutable { // a body's height below the other's feet
    CHECK(lower.climbing()->height > 1.0f);
    CHECK(lower.climbing()->height <= 3.0f - 1.8f + 0.01f);
    CHECK_EQ(lower.climbing()->speed, 0.0f);
    lower.setClimbSpeed(0);
    upper.setClimbSpeed(-2);
  });
  steps.seconds(1, [upper, lower]() mutable {
    CHECK(upper.climbing()->height >= lower.climbing()->height + 1.8f - 0.01f);
    lower.setClimbSpeed(-2); // it gives way
  });
  steps.until([upper, lower] { return !upper.climbing() && !lower.climbing(); }, "both are down", 300,
              [upper, lower] {
                CHECK_NEAR(feetOf(upper).y, 0.0f, 0.1f);
                CHECK_NEAR(feetOf(lower).y, 0.0f, 0.1f);
              });
}

TEST_CASE(climb_an_agent_waits_behind_the_climber_and_goes_on) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.4f, 0, 0));
  GameEntity agent = engine.create("Agent", Desc().at(-6, kMiddle, 0).character().agent(NavAgent()));
  steps.step(3, [&engine, player, agent, ladder]() mutable {
    CHECK(engine.navigation().build(glm::vec3(-12, -3, -5), glm::vec3(10, 8, 5)));
    CHECK(player.climb(ladder));
    player.setClimbSpeed(2);
    CHECK(agent.moveTo(glm::vec3(6, 3, 0)));
  });
  steps.until([player] { return player.climbing()->height > 2.2f; }, "the player is on its way up", 200,
              [player]() mutable { player.setClimbSpeed(0); });
  steps.until([agent] { return agent.navLink().valid(); }, "the agent comes after it", 400);
  steps.seconds(2, [player, agent]() mutable {
    CHECK(agent.navLink().valid());
    CHECK(feetOf(agent).y <= feetOf(player).y - 1.8f + 0.02f);
    CHECK_NEAR(agent.forward().x, 1.0f, 0.05f); // toward the ladder, waiting too
    player.setClimbSpeed(2);
  });
  steps.until([agent] { return agent.agentState() == "arrived"; }, "the agent is up as well", 600,
              [agent] { CHECK_NEAR(feetOf(agent).y, 3.0f, 0.1f); });
}

TEST_CASE(climb_agents_go_up_the_same_way) {
  ladderScene(engine);
  GameEntity agent = engine.create("Agent", Desc().at(-4, kMiddle, 0).character().agent(NavAgent()));
  steps.step(3, [&engine, agent]() mutable {
    CHECK(engine.navigation().build(glm::vec3(-12, -3, -5), glm::vec3(10, 8, 5)));
    CHECK(agent.moveTo(glm::vec3(6, 3, 0)));
  });
  auto up = std::make_shared<bool>(false);
  steps.until(
      [agent, up] {
        const glm::vec3 feet = feetOf(agent);
        if (agent.navLink().valid() && feet.y > 0.3f && feet.y < 2.7f) {
          *up = true;
          CHECK(feet.x < 0.1f); // in front of the platform, not through it
          CHECK_NEAR(agent.climbing()->height, feet.y, 0.02f);
          CHECK_NEAR(agent.climbing()->speed, 1.75f, 0.1f); // half its speed
          CHECK(!agent.climbing()->over);
        }
        return agent.agentState() == "arrived";
      },
      "it is up", 600, [up] { CHECK(*up); });
}

// Head-on, the agent holds its place and the climber has to give way; both get where they were going
TEST_CASE(climb_an_agent_coming_down_waits_for_the_climber) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.4f, 0, 0));
  GameEntity agent = engine.create("Agent", Desc().at(4, 3 + kMiddle, 0).character().agent(NavAgent()));
  steps.step(3, [&engine, player, agent, ladder]() mutable {
    CHECK(engine.navigation().build(glm::vec3(-12, -3, -5), glm::vec3(10, 8, 5)));
    CHECK(player.climb(ladder));
    CHECK(agent.moveTo(glm::vec3(-6, 0, 2)));
  });
  steps.until([agent] { return agent.climbing() && agent.climbing()->speed == 0.0f; }, "the agent comes to it", 600);
  steps.seconds(1, [player, agent]() mutable {
    CHECK(feetOf(agent).y >= feetOf(player).y + 1.8f - 0.05f);
    player.setClimbSpeed(1);
  });
  steps.seconds(1, [player, agent]() mutable {
    CHECK_EQ(player.climbing()->speed, 0.0f);
    CHECK(feetOf(agent).y >= feetOf(player).y + 1.8f - 0.05f);
    player.setClimbSpeed(-2);
  });
  steps.until([player] { return !player.climbing(); }, "the player is off", 200,
              [player]() mutable { player.teleport(glm::vec3(-3, kMiddle, -3)); });
  steps.until([agent] { return agent.agentState() == "arrived"; }, "the agent is down", 600);
}

TEST_CASE(climb_ends_for_one_that_becomes_an_agent_and_at_a_stop) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.4f, 0, 0));
  const Events events = watch(engine);
  steps.step(3, [&engine, player, ladder]() mutable {
    CHECK(player.climb(ladder));
    engine.getComponentManager().addInPlace<NavAgent>(player.id());
  });
  steps.step(3, [&engine, player, ladder, events]() mutable {
    CHECK(!player.climbing());
    CHECK_EQ(events->size(), size_t(2));
    engine.removeComponent<NavAgent>(player.id());
    CHECK(player.climb(ladder)); // in the frame it stops being one
  });
  steps.step(20, [&engine, player, events] {
    CHECK(player.climbing().has_value());
    CHECK_EQ(events->size(), size_t(3));
    engine.getSystemManager().getSystem<NavigationSystem>().cancelLinks(); // what the editor's Stop does
    CHECK(!player.climbing());
  });
  steps.step(20, [&engine, player, events] {
    CHECK_EQ(events->size(), size_t(3)); // nobody hears of it
    CHECK(grounded(engine, player));
  });
}

TEST_CASE(climb_a_leap_does_not_follow_a_teleport) {
  GameEntity ladder = ladderScene(engine);
  GameEntity player = hero(engine, glm::vec3(-0.4f, 0, 0));
  auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
  steps.step(20, [player, ladder]() mutable { CHECK(player.climb(ladder)); });
  steps.step(20, [&physics, player]() mutable {
    player.finishNavLink();
    physics.launchCharacter(player.id(), 6);
    player.teleport(glm::vec3(-5, kMiddle, 0));
  });
  steps.step(8, [player] { CHECK_NEAR(feetOf(player).y, 0.0f, 0.05f); });
}
