// Links of the navigation map (NavLink): paths and agents that jump, climb or walk where the ground does not lead.

#include "components/characterController.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/rigidBody.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/physics/physicsSystem.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace {
// Two floors, tops at y = 0 and y = `height`, with a gap of 3 units between them (x from -1.5 to 1.5)
void twoFloors(Engine &engine, float height = 0.0f) {
  engine.create("Near", Desc("box").at(-6.5f, -0.5f, 0).size(10, 1, 10).body(BodyType::Static));
  engine.create("Far", Desc("box").at(6.5f, height - 0.5f, 0).size(10, 1, 10).body(BodyType::Static));
}

GameEntity linkAcross(Engine &engine, float height = 0.0f, NavLink link = NavLink()) {
  GameEntity entity = engine.create("Link", Desc().at(-2, 0, 0));
  link.to = glm::vec3(4, height, 0);
  entity.setNavLink(link);
  return entity;
}

bool buildMap(Engine &engine) { return engine.navigation().build(glm::vec3(-12, -3, -6), glm::vec3(12, 8, 6)); }

GameEntity walker(Engine &engine, float x, const NavAgent &settings = NavAgent()) {
  return engine.create("Agent", Desc().at(x, 0.9f, 0).character().agent(settings));
}

struct Seen {
  std::vector<std::string> events;
  float highest = -100.0f, lowest = 100.0f;
};
std::shared_ptr<Seen> watch(Engine &engine) {
  auto seen = std::make_shared<Seen>();
  engine.onNavLink([seen](const GameEntity &agent, const GameEntity &link, bool started) {
    seen->events.push_back(agent.name() + (started ? " starts " : " ends ") + link.name());
  });
  return seen;
}
} // namespace

TEST_CASE(nav_link_agent_jumps_a_gap_and_comes_back) {
  twoFloors(engine);
  GameEntity link = linkAcross(engine);
  GameEntity agent = walker(engine, -8);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent, link]() mutable {
    CHECK(buildMap(engine));
    CHECK(engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(link.id()));
    const std::vector<glm::vec3> path = engine.navigation().findPath(glm::vec3(-8, 0, 0), glm::vec3(8, 0, 0));
    CHECK_EQ(path.size(), size_t(4)); // the link's ends are points of it, though all is in one line
    if (path.size() == 4)
      CHECK(path[1].x < -1.5f && path[2].x > 1.5f);
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  const auto arrived = [&engine, agent, link, seen] {
    seen->highest = std::max(seen->highest, agent.position().y);
    seen->lowest = std::min(seen->lowest, agent.position().y);
    if (seen->events.size() == 2) // over: it goes on, never back to where it jumped from
      CHECK(agent.position().x > 1.9f || agent.agentState() != "moving");
    if (seen->events.size() % 2 == 1) {
      CHECK_EQ(agent.navLink().id(), link.id());
      CHECK_EQ(agent.agentState(), std::string("moving"));
      CHECK(!engine.tryGet<CharacterController>(agent.id())->onGround);
    }
    return agent.agentState() == "arrived";
  };
  steps.until(arrived, "the agent reaches the other floor", 600, [agent, seen]() mutable {
    CHECK_NEAR(agent.position().x, 8.0f, 0.6f);
    CHECK(seen->events == std::vector<std::string>({"Agent starts Link", "Agent ends Link"}));
    CHECK_NEAR(seen->highest, 0.9f + 0.5f, 0.15f); // the arc's top, jumpHeight up
    CHECK(seen->lowest > 0.75f);                   // never down the gap
    CHECK_EQ(agent.navLink().id(), Entity(-1));
    CHECK(agent.moveTo(glm::vec3(-8, 0, 0)));
  });
  steps.until(arrived, "and comes back over it", 600, [&engine, agent, seen] {
    CHECK_NEAR(agent.position().x, -8.0f, 0.6f);
    CHECK_EQ(seen->events.size(), size_t(4));
    CHECK(engine.tryGet<CharacterController>(agent.id())->onGround);
  });
}

TEST_CASE(nav_link_one_way_disabled_removed_and_moved) {
  twoFloors(engine);
  NavLink oneWay;
  oneWay.bidirectional = false;
  GameEntity link = linkAcross(engine, 0.0f, oneWay);
  const glm::vec3 west(-8, 0, 0), east(8, 0, 0);
  const auto path = [&engine](const glm::vec3 &from, const glm::vec3 &to) {
    return !engine.navigation().findPath(from, to).empty();
  };
  steps.step(3, [&engine, path, west, east, link] {
    CHECK(buildMap(engine));
    CHECK(path(west, east));
    CHECK(!path(east, west));
    engine.tryGet<NavLink>(link.id())->enabled = false;
  });
  steps.step(2, [&engine, path, west, east, link] { // noticed with nothing asked for
    CHECK(!path(west, east));
    CHECK(!engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(link.id()));
    engine.tryGet<NavLink>(link.id())->enabled = true;
    engine.tryGet<NavLink>(link.id())->bidirectional = true;
  });
  steps.step(2, [&engine, path, west, east, link] {
    CHECK(path(west, east));
    CHECK(path(east, west));
    engine.tryGet<NavLink>(link.id())->to = glm::vec3(1.5f, 0, 0); // ends over the gap
  });
  steps.step(2, [&engine, path, west, east, link]() mutable {
    CHECK(!path(west, east));
    CHECK(!engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(link.id()));
    engine.tryGet<NavLink>(link.id())->to = glm::vec3(4, 0, 0);
    link.setPosition(glm::vec3(-2, 0, 3)); // elsewhere along the edge
  });
  steps.step(2, [&engine, path, west, east, link] {
    CHECK(path(west, east));
    engine.navigation().rebuild(glm::vec3(1, -1, -5), glm::vec3(12, 1, 5)); // the far side alone made again
    CHECK(path(west, east));
    engine.entity(link.id()).destroy();
  });
  steps.step(2, [path, west, east] { CHECK(!path(west, east)); });
}

TEST_CASE(nav_link_end_beside_a_tiles_border_finds_the_ground_past_it) {
  // The map's tiles meet at x = 0.8; the far ground's strip before that is too thin to keep, so the only ground near
  // the link's end is the next tile's, where Detour does not look
  engine.create("Near", Desc("box").at(-6.5f, -0.5f, 0).size(7, 1, 10).body(BodyType::Static));
  engine.create("Far", Desc("box").at(4, -0.5f, 0).size(8, 1, 10).body(BodyType::Static));
  GameEntity entity = engine.create("Link", Desc().at(-3.5f, 0, 2));
  NavLink link;
  link.to = glm::vec3(4, 0, 0);
  entity.setNavLink(link);
  GameEntity agent = walker(engine, -8);
  steps.step(3, [&engine, entity]() mutable {
    CHECK(engine.navigation().build(glm::vec3(-12, -2, -6), glm::vec3(12, 8, 6)));
    CHECK(engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(entity.id()));
    engine.navigation().rebuild(glm::vec3(-12, -2, -6), glm::vec3(12, 8, 6)); // and stays so
    CHECK(engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(entity.id()));
    entity.setPosition(glm::vec3(-3.5f, 0, -2)); // and when it comes to be there later
  });
  steps.step(2, [&engine, agent, entity]() mutable {
    CHECK(engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(entity.id()));
    CHECK(agent.moveTo(glm::vec3(6, 0, 0)));
  });
  steps.until([agent] { return agent.agentState() == "arrived"; }, "it is across", 400);
}

TEST_CASE(nav_link_that_leads_nowhere_does_not_draw_agents) {
  twoFloors(engine);
  NavLink link;
  link.to = glm::vec3(2, 0, 0); // over the gap
  GameEntity entity = engine.create("Link", Desc().at(-2, 0, 3));
  entity.setNavLink(link);
  GameEntity agent = walker(engine, -5);
  steps.step(3, [&engine, agent, entity]() mutable {
    CHECK(buildMap(engine));
    CHECK(!engine.getSystemManager().getSystem<NavigationSystem>().isLinkConnected(entity.id()));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.seconds(3, [agent] { // as near as the ground goes, not at the link's end
    CHECK_EQ(agent.agentState(), std::string("unreachable"));
    CHECK(std::abs(agent.position().z) < 1.0f);
  });
}

TEST_CASE(nav_link_agent_that_does_not_use_links_stays) {
  twoFloors(engine);
  linkAcross(engine);
  NavAgent settings;
  settings.useLinks = false;
  GameEntity agent = walker(engine, -5, settings);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.seconds(3, [agent, seen] {
    CHECK_EQ(agent.agentState(), std::string("unreachable"));
    CHECK(agent.position().x < -1.0f);
    CHECK(seen->events.empty());
  });
}

TEST_CASE(nav_link_climbs_and_drops_between_heights) {
  twoFloors(engine, 3.0f);
  NavLink climb;
  climb.type = NavLinkType::Climb;
  linkAcross(engine, 3.0f, climb);
  GameEntity agent = walker(engine, -5);
  // One with no character: its Transform is at its feet
  GameEntity plain = engine.create("Plain", Desc().at(8, 3, 2).agent(NavAgent()));
  steps.step(3, [&engine, agent, plain]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 3, 0)));
    CHECK(plain.moveTo(glm::vec3(-8, 0, 2)));
  });
  steps.until([agent, plain] { return agent.agentState() == "arrived" && plain.agentState() == "arrived"; },
              "both are over", 900,
              [agent, plain] {
                CHECK_NEAR(agent.position().y, 3.9f, 0.1f);
                CHECK_NEAR(plain.position().y, 0.0f, 0.1f);
                CHECK_NEAR(plain.position().x, -8.0f, 0.6f);
              });
}

TEST_CASE(nav_link_walk_keeps_the_character_on_its_feet) {
  twoFloors(engine);
  NavLink walk;
  walk.type = NavLinkType::Walk;
  linkAcross(engine, 0.0f, walk);
  GameEntity agent = walker(engine, -5);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([seen] { return seen->events.size() == 1; }, "it is on the link", 300);
  auto frames = std::make_shared<int>(0);
  steps.until(
      [&engine, agent, seen, frames] {
        if (seen->events.size() == 2)
          return true;
        const CharacterController *character = engine.tryGet<CharacterController>(agent.id());
        if (++*frames > 1) { // (the first is where it starts from)
          CHECK(character->onGround);
          CHECK_NEAR(character->velocity.x, 3.5f, 0.2f);
        }
        return false;
      },
      "it is over", 300, [frames] { CHECK(*frames > 30); });
}

TEST_CASE(nav_link_manual_is_the_scripts_until_it_says_so) {
  twoFloors(engine);
  NavLink manual;
  manual.manual = true;
  linkAcross(engine, 0.0f, manual);
  GameEntity agent = walker(engine, -5);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(!agent.finishNavLink()); // on none
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([seen] { return !seen->events.empty(); }, "it comes to the link", 300);
  steps.step(30, [agent, seen]() mutable {
    CHECK_EQ(seen->events.size(), size_t(1));
    CHECK_NEAR(agent.position().x, -2.0f, 0.3f); // nobody moved it
    CHECK_NEAR(agent.position().y, 0.9f, 0.1f);
    agent.setPosition(glm::vec3(2.2f, 0.95f, 0));
    CHECK(agent.finishNavLink());
  });
  steps.until([agent] { return agent.agentState() == "arrived"; }, "it goes on from there", 300,
              [agent, seen] {
                CHECK_NEAR(agent.position().x, 8.0f, 0.6f);
                CHECK_EQ(seen->events.size(), size_t(2));
              });
}

TEST_CASE(nav_link_crossing_survives_stop_teleport_and_a_new_map) {
  twoFloors(engine);
  GameEntity link = linkAcross(engine);
  engine.tryGet<NavLink>(link.id())->duration = 1.0f;
  GameEntity agent = walker(engine, -5);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([seen] { return seen->events.size() == 1; }, "it jumps", 300);
  steps.step(20, [&engine, agent, link]() mutable { // in the air: the map made again, the link gone, told to stop
    CHECK(buildMap(engine));
    engine.entity(link.id()).destroy();
    agent.stopMoving();
    CHECK_EQ(agent.agentState(), std::string("idle"));
  });
  steps.step(60, [&engine, agent, seen]() mutable { // it lands all the same, and stays there
    CHECK_EQ(seen->events.size(), size_t(2));
    CHECK_NEAR(agent.position().x, 2.0f, 0.4f);
    CHECK_NEAR(agent.position().y, 0.9f, 0.1f);
    linkAcross(engine);
  });
  steps.step(3, [agent]() mutable { CHECK(agent.moveTo(glm::vec3(-8, 0, 0))); });
  steps.until([seen] { return seen->events.size() == 3; }, "it jumps back", 300);
  steps.step(5, [agent]() mutable { agent.setPosition(glm::vec3(8, 0.9f, 3)); }); // the game puts it elsewhere
  steps.step(3, [&engine, agent, seen] {
    CHECK_EQ(seen->events.size(), size_t(4));
    CHECK(agent.position().x > 7.0f);
    CHECK(engine.tryGet<CharacterController>(agent.id())->onGround); // gravity has it again
  });
}

TEST_CASE(nav_link_agent_added_after_a_crossing_is_not_moved_by_it) {
  // The crowd gives an agent's place to the next one; the link the first was on must not go with it
  twoFloors(engine);
  linkAcross(engine);
  GameEntity agent =
      engine.create("Agent", Desc().at(-5, 0, 0).agent(NavAgent())); // no character: goes where it is put
  const auto seen = watch(engine);
  auto other = std::make_shared<GameEntity>();
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([seen] { return seen->events.size() == 1; }, "it jumps", 300,
              [&engine, other] { *other = engine.create("Other", Desc().at(-9, 0, 3).agent(NavAgent())); });
  steps.step(2, [other] { CHECK(other->moveTo(glm::vec3(-9, 0, -3))); });
  const auto last = std::make_shared<float>(-100.0f);
  steps.until(
      [agent, other, seen, last] {
        CHECK_NEAR(other->position().x, -9.0f, 0.5f);
        CHECK(agent.position().x >= *last - 0.01f);
        *last = agent.position().x;
        return agent.agentState() == "arrived" && other->agentState() == "arrived";
      },
      "both arrive", 400);
}

TEST_CASE(nav_link_straight_up_is_climbed) {
  engine.create("Ground", Desc("box").at(0, -0.5f, 0).size(20, 1, 10).body(BodyType::Static));
  engine.create("Deck", Desc("box").at(0, 3.75f, 0).size(6, 0.5f, 10).body(BodyType::Static)); // top at 4
  NavLink ladder;
  ladder.type = NavLinkType::Climb;
  ladder.to = glm::vec3(0, 4, 0);
  engine.create("Ladder", Desc().at(0, 0, 0)).setNavLink(ladder);
  GameEntity agent = walker(engine, -7);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(1.5f, 4, 2)));
  });
  steps.until([agent] { return agent.agentState() == "arrived"; }, "it is on the deck", 900,
              [agent, seen] {
                CHECK_EQ(seen->events.size(), size_t(2));
                CHECK_NEAR(agent.position().y, 4.9f, 0.1f);
              });
}

TEST_CASE(nav_link_moved_away_before_it_jumps_plans_again) {
  twoFloors(engine);
  linkAcross(engine);
  NavAgent slow;
  slow.maxSpeed = 1.0f; // time between the crowd's trigger and the link's very end
  GameEntity agent = walker(engine, -4, slow);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([agent] { return agent.position().x > -2.6f; }, "it is about to jump", 300,
              [agent, seen]() mutable {
                CHECK(seen->events.empty());
                agent.setPosition(glm::vec3(-9, 0.9f, 0));
              });
  steps.seconds(2, [agent, seen] { // it walks from there, not through the air
    CHECK(seen->events.empty());
    CHECK(agent.position().x < -6.0f);
    CHECK_EQ(agent.agentState(), std::string("moving"));
  });
}

TEST_CASE(nav_link_manual_climb_in_small_steps_and_teleport) {
  twoFloors(engine, 3.0f);
  NavLink manual;
  manual.type = NavLinkType::Climb;
  manual.manual = true;
  linkAcross(engine, 3.0f, manual);
  GameEntity agent = walker(engine, -4);
  const auto seen = watch(engine);
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 3, 0)));
  });
  steps.until([seen] { return seen->events.size() == 1; }, "it comes to the link", 300);
  for (int i = 0; i < 60; ++i)
    steps.step(1, [agent]() mutable { agent.setPosition(agent.position() + glm::vec3(0, 0.05f, 0)); });
  steps.step(1, [&engine, agent, seen] { // up by what the script moved it: gravity did not have a say
    CHECK_NEAR(agent.position().y, 0.9f + 3.0f, 0.1f);
    CHECK_EQ(seen->events.size(), size_t(1));
    engine.entity(agent.id()).teleport(glm::vec3(-8, 0.9f, 0)); // a respawn: the script never says it is over
  });
  steps.step(20, [&engine, agent, seen] {
    CHECK_EQ(seen->events.size(), size_t(2));
    CHECK_EQ(agent.navLink().id(), Entity(-1));
    CHECK(engine.tryGet<CharacterController>(agent.id())->onGround);
    CHECK(agent.position().x > -8.0f); // on its way again
  });
}

TEST_CASE(nav_link_limp_or_stripped_of_its_agent_in_the_air) {
  twoFloors(engine);
  GameEntity link = linkAcross(engine);
  engine.tryGet<NavLink>(link.id())->duration = 1.0f;
  GameEntity limp = walker(engine, -4),
             stripped = engine.create("Stripped", Desc().at(-4, 0.9f, 2).character().agent(NavAgent()));
  const auto seen = watch(engine);
  steps.step(3, [&engine, limp, stripped]() mutable {
    CHECK(buildMap(engine));
    CHECK(limp.moveTo(glm::vec3(8, 0, 0)));
    CHECK(stripped.moveTo(glm::vec3(8, 0, 2)));
  });
  steps.until(
      [limp, stripped] { return limp.navLink().valid() && stripped.navLink().valid(); }, "both are in the air", 300,
      [&engine, limp, stripped] {
        engine.getSystemManager().getSystem<PhysicsSystem>().setCharacterEnabled(limp.id(), false); // as a ragdoll does
        engine.removeComponent<NavAgent>(stripped.id());
      });
  steps.step(30, [limp, stripped, seen] {
    CHECK_EQ(seen->events.size(), size_t(4));
    CHECK(!limp.navLink().valid());
    CHECK(stripped.position().y < 0.5f); // falls into the gap
  });
}

TEST_CASE(nav_link_saves_and_loads) {
  NavLink link;
  link.type = NavLinkType::Climb;
  link.to = glm::vec3(1, 2, 3);
  link.bidirectional = false;
  link.radius = 0.9f;
  link.jumpHeight = 1.5f;
  link.duration = 2.0f;
  link.manual = true;
  link.enabled = false;
  engine.create("Ladder", Desc().at(1, 0, 0)).setNavLink(link);
  NavAgent settings;
  settings.useLinks = false;
  engine.create("Troll", Desc().at(0, 0, 0).agent(settings));
  const std::string path = testing::tempDir("nav_link") + "/scene.json";
  CHECK(testing::saveWholeScene(engine, path));
  engine.loadScene(path);
  steps.step(4, [&engine, link] {
    const Entity ladder = engine.find("Ladder").id(), troll = engine.find("Troll").id();
    CHECK(engine.entity(ladder).has("NavLink"));
    const NavLink *loaded = engine.tryGet<NavLink>(ladder);
    CHECK(loaded && *loaded == link);
    const NavAgent *agent = engine.tryGet<NavAgent>(troll);
    CHECK(agent && !agent->useLinks);
  });
}

TEST_CASE(nav_link_arc_starts_ends_and_clears_the_higher_end) {
  NavLink link;
  for (const float height : {-4.0f, 0.0f, 2.0f}) {
    const glm::vec3 from(0), to(3, height, 0);
    CHECK_NEAR(navLinkPoint(link, from, to, 0.0f), from, 1e-4f);
    CHECK_NEAR(navLinkPoint(link, from, to, 1.0f), to, 1e-4f);
    CHECK_NEAR(navLinkPoint(link, from, to, 0.9999f), to, 0.02f); // no jump at the end
    float top = -100.0f;
    for (int i = 0; i <= 200; ++i)
      top = std::max(top, navLinkPoint(link, from, to, static_cast<float>(i) / 200.0f).y);
    CHECK_NEAR(top, std::max(height, 0.0f) + link.jumpHeight, 0.01f);
  }
  link.duration = 3.0f;
  CHECK_NEAR(navLinkSeconds(link, glm::vec3(0), glm::vec3(3, 0, 0), 3.5f), 3.0f, 1e-5f);
}

// Two in a paired animation (GameEntity::pair): the agent that leaves over a link leaves the other one too
TEST_CASE(nav_link_a_crossing_breaks_off_a_pair_and_none_begins_on_it) {
  twoFloors(engine);
  linkAcross(engine);
  GameEntity agent = walker(engine, -4);
  GameEntity other = engine.create("Other", Desc().at(-3.5f, 0.9f, 2).character());
  auto broken = std::make_shared<int>(0);
  engine.onPairEnded([broken](const GameEntity &, const GameEntity &, bool wasBroken) { *broken += wasBroken; });
  steps.step(3, [&engine, agent]() mutable {
    CHECK(buildMap(engine));
    CHECK(agent.moveTo(glm::vec3(8, 0, 0)));
  });
  steps.until([agent]() { return agent.position().x > -2.06f; }, "the agent is about to jump", 200,
              [agent, other]() mutable {
                CHECK(!agent.navLink().valid());
                CHECK(other.pair(agent));
              });
  steps.step(2, [agent, other, broken]() mutable {
    CHECK(agent.navLink().valid());
    CHECK(!agent.pairedWith().valid());
    CHECK_EQ(*broken, 2);
    CHECK(!other.pair(agent));
    CHECK(!agent.pair(other));
  });
}
