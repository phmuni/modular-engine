// Model queries (see systems/physics/modelQueries.h): the box filters that keep Solid drags quick (only the corners and
// faces that can reach each other are tried) give exactly what trying every pair gives, over random poses and moves of
// a character, boxes, a sphere and a cylinder among obstacles of every kind.

#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {
const std::string kKnight = "models/knight/knight.glb";

ModelQueries queriesOf(Engine &engine) {
  return ModelQueries(engine.getComponentManager(), engine.getSystemManager().getSystem<ResourceSystem>(),
                      engine.getSystemManager().getSystem<TransformSystem>());
}

const Mesh &meshOf(Engine &engine, Entity entity) {
  return engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(entity).meshHandle);
}
} // namespace

TEST_CASE(model_queries_filtered_match_exhaustive) {
  auto obstacles = std::make_shared<std::vector<Entity>>();
  auto movers = std::make_shared<std::vector<Entity>>();
  steps.step(0, [&engine, obstacles, movers]() {
    // Obstacles: a floor, turned and stretched boxes, a sphere, a cylinder and a character
    obstacles->push_back(engine.create("Floor", Desc("box").at(0, -0.1f, 0).size(12, 0.2f, 12)).id());
    GameEntity wall = engine.create("Wall", Desc("box").at(2, 1, -1).size(4, 2, 0.3f));
    wall.setRotation(glm::vec3(0, 35, 0));
    obstacles->push_back(wall.id());
    GameEntity tilted = engine.create("Tilted", Desc("box").at(-2, 0.6f, 1).size(1.2f));
    tilted.setRotation(glm::vec3(20, 40, 65));
    obstacles->push_back(tilted.id());
    obstacles->push_back(engine.create("Ball", Desc("sphere").at(-1, 0.8f, -2).size(1.5f)).id());
    obstacles->push_back(engine.create("Pillar", Desc("cylinder").at(1, 1, 2).size(0.6f, 2, 0.6f)).id());
    obstacles->push_back(engine.create("Standing", Desc(kKnight).at(0, 0, 0)).id());
    // What moves (placed by each query's pose, wherever they stand)
    movers->push_back(engine.create("MovingKnight", Desc(kKnight).at(0, 0, 20)).id());
    movers->push_back(engine.create("MovingBox", Desc("box").at(3, 0, 20)).id());
    movers->push_back(engine.create("MovingBall", Desc("sphere").at(6, 0, 20)).id());
    movers->push_back(engine.create("MovingPillar", Desc("cylinder").at(9, 0, 20)).id());
  });
  steps.until(
      [&engine, obstacles, movers]() {
        for (const auto *list : {obstacles.get(), movers.get()})
          for (Entity entity : *list)
            if (engine.getSystemManager()
                    .getSystem<ResourceSystem>()
                    .getMesh(engine.get<Model>(entity).meshHandle)
                    .getCollisionIndices()
                    .empty())
              return false;
        return true;
      },
      "the models' triangles", 300);
  steps.step(1, [&engine, obstacles, movers]() {
    ModelQueries filtered = queriesOf(engine);
    ModelQueries exhaustive = queriesOf(engine);
    exhaustive.exhaustive = true;
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const auto range = [&](float low, float high) { return low + (high - low) * unit(rng); };
    const auto onlyObstacles = [obstacles](Entity entity) {
      return std::find(obstacles->begin(), obstacles->end(), entity) != obstacles->end();
    };

    int sweeps = 0, blocked = 0, sweepMismatches = 0, intersections = 0, intersectMismatches = 0;
    for (Entity moving : *movers) {
      const bool character = moving == movers->front();
      // Untried, the character's and the sphere's thousands of triangles take about a second a query in Debug
      const int samples = character ? 6 : moving == (*movers)[2] ? 8 : 150;
      for (int s = 0; s < samples; ++s) {
        Transform pose(glm::vec3(range(-3.5f, 3.5f), range(-0.3f, 2.0f), range(-3.5f, 3.5f)),
                       glm::vec3(range(-180, 180), range(-180, 180), range(-180, 180)) *
                           (unit(rng) < 0.3f ? 0.0f : 1.0f),
                       glm::vec3(range(0.4f, 1.6f), range(0.4f, 1.6f), range(0.4f, 1.6f)));
        if (character)
          pose.rotation = glm::vec3(0, pose.rotation.y, 0);
        glm::vec3 delta(range(-1, 1), range(-1, 1), range(-1, 1));
        if (glm::length(delta) < 1e-3f)
          delta = glm::vec3(0, -1, 0);
        // Drags of every size: a pixel's nudge to a long throw, and straight down onto the floor
        delta = glm::normalize(delta) * (unit(rng) < 0.3f ? range(0.001f, 0.05f) : range(0.1f, 4.0f));
        if (unit(rng) < 0.2f)
          delta = glm::vec3(0, -range(0.1f, 3.0f), 0);

        const SweepResult a = filtered.sweep(moving, pose, delta, onlyObstacles);
        const SweepResult b = exhaustive.sweep(moving, pose, delta, onlyObstacles);
        ++sweeps;
        if (b.fraction < 1.0f)
          ++blocked;
        if (a.fraction != b.fraction || a.blocker != b.blocker || a.normal != b.normal) {
          ++sweepMismatches;
          testing::context().fail("sweep " + std::to_string(sweeps) + " of entity " + std::to_string(moving) +
                                  ": filtered " + std::to_string(a.fraction) + " by " + std::to_string(a.blocker) +
                                  ", exhaustive " + std::to_string(b.fraction) + " by " + std::to_string(b.blocker));
        }
        for (Entity other : *obstacles) {
          const bool x = filtered.intersects(moving, pose, other);
          const bool y = exhaustive.intersects(moving, pose, other);
          intersections += y ? 1 : 0;
          if (x != y) {
            ++intersectMismatches;
            testing::context().fail("intersects of entity " + std::to_string(moving) + " with " +
                                    std::to_string(other) + " differs");
          }
        }
      }
    }
    CHECK_EQ(sweepMismatches, 0);
    CHECK_EQ(intersectMismatches, 0);
    // Not vacuous: many of the moves are stopped, and many poses overlap something
    CHECK(blocked > sweeps / 5);
    CHECK(intersections > 50);
    std::printf("model queries: %d sweeps (%d blocked), %d intersecting pairs\n", sweeps, blocked, intersections);
  });
}

// A piece that is not skinned (the knight's helmet, sword, shield and cape) is stored in its node's space: a query
// meets it where the rest pose draws it, not at the model's origin
TEST_CASE(model_queries_find_the_rigid_parts_of_an_animated_model_in_place) {
  const GameEntity knight = engine.create("Knight", Desc(kKnight));
  steps.until([&engine, knight]() { return !meshOf(engine, knight.id()).getCollisionIndices().empty(); },
              "the knight's triangles", 300);
  steps.step(1, [&engine, knight]() {
    const Mesh &mesh = meshOf(engine, knight.id());
    glm::vec3 low(1e9f), high(-1e9f);
    for (const uint32_t index : mesh.getCollisionIndices()) {
      low = glm::min(low, mesh.getCollisionVertices()[index]);
      high = glm::max(high, mesh.getCollisionVertices()[index]);
    }
    CHECK_NEAR(glm::distance(low, mesh.getBoundsMin()), 0.0f, 1e-3f);
    CHECK_NEAR(glm::distance(high, mesh.getBoundsMax()), 0.0f, 1e-3f);

    const int helmet = mesh.findSubmesh("Knight_Helmet");
    CHECK(helmet >= 0);
    const auto onlyKnight = [knight](Entity entity) { return entity == knight.id(); };
    const auto hit = queriesOf(engine).raycast(glm::vec3(0, 10, 0), glm::vec3(0, -1, 0), 20.0f, onlyKnight);
    CHECK(hit.has_value());
    if (hit) {
      CHECK_EQ(hit->submesh, helmet);
      CHECK(hit->point.y > mesh.getBoundsMax().y * 0.8f);
    }
  });
}
