// Many animated characters: posed by several threads as by one, and the ones small on the screen less often than every
// frame, with their clocks going on as ever.

#include "components/animator.h"
#include "components/camera.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/workerPool.h"
#include "systems/animation/animationSystem.h"
#include "systems/physics/physicsSystem.h"
#include "testing.h"
#include <algorithm>
#include <memory>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kAnimator = "../examples/assets/games/knight/animators/knight.json"; // layers and foot IK

AnimationSystem &animations(Engine &engine) { return engine.getSystemManager().getSystem<AnimationSystem>(); }

std::vector<glm::mat4> jointsOf(Engine &engine, const GameEntity &entity) {
  const std::vector<glm::mat4> *joints = animations(engine).getJointMatrices(entity.id());
  return joints ? *joints : std::vector<glm::mat4>();
}

GameEntity knight(Engine &engine, int number, const glm::vec3 &at) {
  GameEntity entity = engine.create("Knight" + std::to_string(number), Desc(kKnight).at(at.x, at.y, at.z));
  entity.setAnimator(kAnimator);
  entity.setParam("forward", 0.5f * static_cast<float>(number % 7));
  return entity;
}
} // namespace

TEST_CASE(worker_pool_does_every_item_once) {
  (void)engine;
  auto check = []() {
    WorkerPool pool;
    for (size_t count : {0, 1, 3, 4, 5, 100, 1000})
      for (int again = 0; again < 200; ++again) {
        std::vector<int> done(count, 0);
        std::atomic<bool> good{true};
        pool.run(count, 4, [&](size_t item, size_t worker) {
          ++done[item];
          if (worker >= pool.size())
            good = false;
        });
        CHECK(good);
        CHECK(std::all_of(done.begin(), done.end(), [](int times) { return times == 1; }));
      }
  };
  steps.step(0, check);
}

TEST_CASE(animation_threads_pose_as_one_does) {
  auto knights = std::make_shared<std::vector<GameEntity>>();
  steps.step(0, [&engine, knights]() {
    engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(60, 1, 60).body(BodyType::Static));
    for (int i = 0; i < 40; ++i)
      knights->push_back(knight(engine, i, glm::vec3((i % 8) * 2.0f, 0.0f, (i / 8) * -2.0f)));
  });
  steps.step(20, [knights]() {
    for (size_t i = 0; i < knights->size(); i += 2)
      (*knights)[i].trigger(i % 4 ? "attack" : "dodge");
    for (size_t i = 1; i < knights->size(); i += 5)
      (*knights)[i].lookAt(glm::vec3(0, 5, 10));
  });
  for (int moment = 0; moment < 6; ++moment) // in the middle of fades, and after
    steps.step(4, [&engine, knights]() {
      AnimationSystem &system = animations(engine);
      system.setParallel(false);
      system.update(0.0f);
      std::vector<std::vector<glm::mat4>> alone;
      for (const GameEntity &entity : *knights)
        alone.push_back(jointsOf(engine, entity));
      system.setParallel(true);
      for (int again = 0; again < 20; ++again)
        system.update(0.0f);
      CHECK_EQ(system.posedCount(), knights->size());
      for (size_t i = 0; i < knights->size(); ++i) {
        CHECK(!alone[i].empty());
        CHECK(jointsOf(engine, (*knights)[i]) == alone[i]);
      }
    });
}

TEST_CASE(animation_of_small_characters_is_posed_less_often) {
  auto all = std::make_shared<std::vector<GameEntity>>();
  auto changes = std::make_shared<std::vector<int>>(4, 0);
  auto before = std::make_shared<std::vector<std::vector<glm::mat4>>>(4);
  auto count = [&engine, all, changes, before]() {
    for (size_t i = 0; i < all->size(); ++i) {
      std::vector<glm::mat4> joints = jointsOf(engine, (*all)[i]);
      (*changes)[i] += joints != (*before)[i];
      (*before)[i] = std::move(joints);
    }
  };
  steps.step(0, [&engine, all]() {
    engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0, 1, 0), glm::vec3(0, 1, -10));
    animations(engine).setDetailBySize(true);
    for (float distance : {4.0f, 25.0f, 200.0f, 200.0f}) {
      GameEntity entity = engine.create("Knight", Desc(kKnight).at(0, 0, -distance));
      entity.play("Walking_A");
      all->push_back(entity);
    }
    engine.get<Model>(all->back().id()).lod = false; // at full detail always
  });
  steps.step(10, [count, changes]() {
    count();
    std::fill(changes->begin(), changes->end(), 0);
  });
  for (int frame = 0; frame < 60; ++frame)
    steps.step(1, count);
  steps.step(0, [&engine, all, changes]() {
    CHECK_EQ((*changes)[0], 60);
    CHECK_NEAR(static_cast<float>((*changes)[1]), 30.0f, 1.0f);
    CHECK_NEAR(static_cast<float>((*changes)[2]), 15.0f, 1.0f);
    CHECK_EQ((*changes)[3], 60);
    // The clocks are the same
    for (const GameEntity &entity : *all)
      CHECK_NEAR(engine.get<Animator>(entity.id()).time, engine.get<Animator>(all->front().id()).time, 1e-4f);
    engine.graphics().setLodBias(0.0f); // the player wants all of it
    std::fill(changes->begin(), changes->end(), 0);
  });
  for (int frame = 0; frame < 20; ++frame)
    steps.step(1, count);
  steps.step(0, [all, changes]() {
    CHECK(*std::min_element(changes->begin(), changes->end()) >= 19);
    (*all)[2].destroy();
  });
  steps.step(3, [&engine, all]() { CHECK_EQ(animations(engine).posedCount(), size_t(3)); });
}

// The rays foot IK casts together find what each would alone
TEST_CASE(physics_group_of_rays_is_as_one_by_one) {
  steps.step(0, [&engine]() {
    for (int i = 0; i < 12; ++i) {
      GameEntity box = engine.create("Box", Desc("box")
                                                .at((i % 4) * 1.5f, (i % 3) * 0.4f, (i / 4) * 1.5f)
                                                .size(1.0f + 0.2f * (i % 3), 0.5f, 1.4f)
                                                .body(i % 2 ? BodyType::Static : BodyType::Kinematic,
                                                      i % 5 == 0 ? BodyShape::Sphere : BodyShape::Box));
      engine.get<Transform>(box.id()).rotation = glm::vec3(13.0f * i, 31.0f * i, 7.0f * i);
    }
  });
  steps.step(3, [&engine]() {
    const auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
    int hits = 0;
    for (const glm::vec3 &direction : {glm::vec3(0, -1, 0), glm::vec3(0.4f, -1.0f, 0.3f)})
      for (int i = 0; i < 400; ++i) {
        const glm::vec3 origin(-1.0f + 0.35f * (i % 20), 3.0f, -1.0f + 0.25f * (i / 20));
        const glm::vec3 origins[3] = {origin, origin + glm::vec3(0.2f, 0.1f, 0.0f),
                                      origin - glm::vec3(0.2f, 0.0f, 0.3f)};
        std::optional<RayHit> together[3];
        QueryOptions options;
        options.accept = [i](Entity entity) { return entity % 5 != i % 5; };
        physics.raycastGroup(origins, 3, direction, 4.0f, options, together);
        for (int ray = 0; ray < 3; ++ray) {
          const std::optional<RayHit> alone = physics.raycast(origins[ray], direction, 4.0f, options);
          CHECK_EQ(alone.has_value(), together[ray].has_value());
          if (!alone || !together[ray])
            continue;
          ++hits;
          CHECK_EQ(alone->entity, together[ray]->entity);
          CHECK_NEAR(alone->distance, together[ray]->distance, 1e-4f);
          CHECK_NEAR(glm::distance(alone->point, together[ray]->point), 0.0f, 1e-4f);
          CHECK_NEAR(glm::distance(alone->normal, together[ray]->normal), 0.0f, 1e-3f);
        }
      }
    CHECK(hits > 500);
  });
}
