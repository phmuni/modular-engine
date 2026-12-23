// Spring bones: secondary motion on bone chains (lag, gravity, length preservation, colliders, teleport reset,
// pause hold, rate independence, parallel determinism, missing bone warnings, save/load, and ragdoll coexistence).

#include "components/animator.h"
#include "components/model.h"
#include "components/springBones.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace {
const std::string kTentacle = "models/tentacle/tentacle.glb";
const std::string kBanner = "models/banner/banner.glb";
const std::string kKnight = "models/knight/knight.glb";
const std::string kFootIK = "../tests/fixtures/animators/footik.json";

const MeshAnimation &animationOf(Engine &engine, Entity entity) {
  const Model &model = engine.get<Model>(entity);
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

AnimationSystem &animationSystem(Engine &engine) { return engine.getSystemManager().getSystem<AnimationSystem>(); }

glm::vec3 nodeWorldPos(Engine &engine, Entity entity, const std::string &name) {
  const Skeleton &skeleton = animationOf(engine, entity).skeleton;
  const int node = findSkeletonNode(skeleton, name);
  CHECK(node >= 0);
  const std::vector<glm::mat4> *globals = animationSystem(engine).getNodeGlobals(entity);
  CHECK(globals != nullptr);
  const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(entity));
  return glm::vec3((world * (*globals)[node])[3]);
}

float maxJointDiff(Engine &engine, Entity a, Entity b) {
  const auto &sys = animationSystem(engine);
  const auto &ja = *sys.getJointMatrices(a);
  const auto &jb = *sys.getJointMatrices(b);
  CHECK_EQ(ja.size(), jb.size());
  float most = 0.0f;
  for (size_t i = 0; i < ja.size(); ++i)
    for (int c = 0; c < 4; ++c)
      most = std::max(most, glm::length(ja[i][c] - jb[i][c]));
  return most;
}

bool allJointsFinite(Engine &engine, Entity entity) {
  const std::vector<glm::mat4> *joints = animationSystem(engine).getJointMatrices(entity);
  if (!joints || joints->empty())
    return false;
  for (const glm::mat4 &m : *joints)
    for (int c = 0; c < 4; ++c)
      for (int r = 0; r < 4; ++r)
        if (!std::isfinite(m[c][r]))
          return false;
  return true;
}

SpringBones tentacleSprings(float stiffness = 1.0f, float drag = 0.4f, glm::vec3 gravity = glm::vec3(0.0f),
                            float radius = 0.02f) {
  SpringBones sb;
  SpringChain chain;
  chain.root = "Joint0";
  chain.stiffness = stiffness;
  chain.drag = drag;
  chain.gravity = gravity;
  chain.radius = radius;
  sb.chains.push_back(chain);
  return sb;
}

SpringBones bannerSprings(float stiffness = 0.8f, float drag = 0.4f, glm::vec3 gravity = glm::vec3(0.0f, -1.0f, 0.0f)) {
  SpringBones sb;
  SpringChain chain;
  chain.root = "banner_root";
  chain.stiffness = stiffness;
  chain.drag = drag;
  chain.gravity = gravity;
  sb.chains.push_back(chain);
  return sb;
}

void checkTentacleLengths(Engine &engine, Entity entity, float expectedSegment = 0.75f, float tolerance = 0.01f) {
  const char *names[] = {"Joint0", "Joint1", "Joint2", "Joint3"};
  for (int i = 0; i < 3; ++i) {
    const float len = glm::length(nodeWorldPos(engine, entity, names[i + 1]) - nodeWorldPos(engine, entity, names[i]));
    CHECK_NEAR(len, expectedSegment, expectedSegment * tolerance);
  }
}
} // namespace

TEST_CASE(spring_bones_without_the_component_pose_as_before) {
  GameEntity a = engine.create("TentacleA", Desc(kTentacle).at(0, 0, 0));
  GameEntity b = engine.create("TentacleB", Desc(kTentacle).at(3, 0, 0));
  a.play("Sway");
  b.play("Sway");
  steps.seconds(0.8f, [&engine, a, b]() { CHECK_EQ(maxJointDiff(engine, a.id(), b.id()), 0.0f); });
}

TEST_CASE(spring_bones_stay_on_the_animated_pose_when_still) {
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 0, 0));
  GameEntity twin = engine.create("Twin", Desc(kTentacle).at(3, 0, 0));
  spring.play("Sway");
  twin.play("Sway");
  engine.get<Animator>(spring.id()).playing = false;
  engine.get<Animator>(twin.id()).playing = false;
  spring.setSpringBones(tentacleSprings(3.0f, 0.5f, glm::vec3(0.0f)));
  steps.seconds(2.0f, [&engine, spring, twin]() { CHECK(maxJointDiff(engine, spring.id(), twin.id()) < 1e-3f); });
}

TEST_CASE(spring_bones_lag_when_the_model_moves) {
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 0, 0));
  GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 0, 0));
  spring.play("Sway");
  twin.play("Sway");
  engine.get<Animator>(spring.id()).playing = false;
  engine.get<Animator>(twin.id()).playing = false;
  spring.setSpringBones(tentacleSprings(3.0f, 0.5f, glm::vec3(0.0f)));

  // Settle initial frame, then move sideways (+X) at 3 m/s for 0.5 s (30 frames at 60 Hz)
  steps.step(3, []() {});
  for (int i = 0; i < 30; ++i) {
    steps.step(1, [spring, twin]() mutable {
      const float stepX = 3.0f / 60.0f;
      spring.setPosition(spring.position() + glm::vec3(stepX, 0.0f, 0.0f));
      twin.setPosition(twin.position() + glm::vec3(stepX, 0.0f, 0.0f));
    });
  }
  steps.step(1, [&engine, spring, twin]() {
    const glm::vec3 springTip = nodeWorldPos(engine, spring.id(), "Tip");
    const glm::vec3 twinTip = nodeWorldPos(engine, twin.id(), "Tip");
    CHECK(twinTip.x - springTip.x > 0.05f);
    checkTentacleLengths(engine, spring.id());
  });
  // Stop moving; 1.5 s later the tip is back within 0.01 m of the twin
  steps.seconds(1.5f, [&engine, spring, twin]() {
    const glm::vec3 springTip = nodeWorldPos(engine, spring.id(), "Tip");
    const glm::vec3 twinTip = nodeWorldPos(engine, twin.id(), "Tip");
    CHECK_NEAR(glm::length(springTip - twinTip), 0.0f, 0.01f);
  });
}

TEST_CASE(spring_bones_hang_with_gravity) {
  // Turned horizontal (90 degrees around Z so local +Y points along world -X)
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 4, 3));
  spring.setRotation(glm::vec3(0, 0, 90));
  twin.setRotation(glm::vec3(0, 0, 90));
  engine.getComponentManager().addInPlace<Animator>(twin.id()).playing = false;
  spring.setSpringBones(tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.0f, 0.0f)));
  engine.get<Animator>(spring.id()).playing = false;
  steps.seconds(1.0f, [&engine, spring, twin]() {
    const glm::vec3 springTip = nodeWorldPos(engine, spring.id(), "Tip");
    const glm::vec3 twinTip = nodeWorldPos(engine, twin.id(), "Tip");
    CHECK(springTip.y < twinTip.y - 0.1f);
    checkTentacleLengths(engine, spring.id());
  });
}

TEST_CASE(spring_bones_keep_their_lengths) {
  GameEntity horizontal = engine.create("Horiz", Desc(kTentacle).at(0, 4, 0));
  horizontal.setRotation(glm::vec3(0, 0, 90));
  horizontal.setSpringBones(tentacleSprings(0.2f, 0.3f, glm::vec3(0.0f, -1.5f, 0.0f)));
  GameEntity moving = engine.create("Moving", Desc(kTentacle).at(0, 0, 4));
  moving.setSpringBones(tentacleSprings(1.0f, 0.4f, glm::vec3(0.0f)));
  for (int i = 0; i < 40; ++i) {
    steps.step(1, [&engine, horizontal, moving, i]() mutable {
      moving.setPosition(moving.position() + glm::vec3(3.0f / 60.0f, 0.0f, 0.0f));
      if (i > 2) {
        checkTentacleLengths(engine, horizontal.id());
        checkTentacleLengths(engine, moving.id());
      }
    });
  }
}

TEST_CASE(spring_bones_are_pushed_out_of_colliders) {
  // Turned 90 deg around Z: local +Y points along world -X, local -X points along world -Y.
  // Placing a sphere at Joint0 local offset (-0.6, 2.25, 0) puts it directly below where Joint3/Tip fall.
  const glm::vec3 sphereOffset(-0.6f, 2.25f, 0.0f);
  const float colliderRadius = 0.6f;
  const float chainRadius = 0.05f;
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  spring.setRotation(glm::vec3(0, 0, 90));
  SpringBones sb = tentacleSprings(0.1f, 0.3f, glm::vec3(0.0f, -2.0f, 0.0f), chainRadius);
  SpringCollider col;
  col.bone = "Joint0";
  col.offset = sphereOffset;
  col.tail = sphereOffset;
  col.radius = colliderRadius;
  sb.colliders.push_back(col);
  spring.setSpringBones(sb);
  steps.seconds(1.2f, [&engine, spring, sphereOffset, colliderRadius, chainRadius]() {
    const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(spring.id()));
    const Skeleton &skeleton = animationOf(engine, spring.id()).skeleton;
    const int joint0 = findSkeletonNode(skeleton, "Joint0");
    const glm::mat4 joint0World = world * (*animationSystem(engine).getNodeGlobals(spring.id()))[joint0];
    const glm::vec3 sphereCenter = glm::vec3(joint0World * glm::vec4(sphereOffset, 1.0f));
    const glm::vec3 tipPos = nodeWorldPos(engine, spring.id(), "Tip");
    const float dist = glm::length(tipPos - sphereCenter);
    CHECK(dist >= colliderRadius + chainRadius - 1e-3f);
  });
}

TEST_CASE(spring_bones_reset_after_a_teleport) {
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 0, 0));
  GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 0, 0));
  engine.getComponentManager().addInPlace<Animator>(twin.id());
  spring.setSpringBones(tentacleSprings(1.0f, 0.4f, glm::vec3(0.0f)));
  steps.step(2, []() {});
  for (int i = 0; i < 20; ++i) {
    steps.step(1, [spring, twin]() mutable {
      spring.setPosition(spring.position() + glm::vec3(3.0f / 60.0f, 0.0f, 0.0f));
      twin.setPosition(twin.position() + glm::vec3(3.0f / 60.0f, 0.0f, 0.0f));
    });
  }
  steps.step(1, [&engine, spring, twin]() {
    engine.entity(spring.id()).teleport(glm::vec3(50.0f, 0.0f, 0.0f));
    engine.entity(twin.id()).teleport(glm::vec3(50.0f, 0.0f, 0.0f));
  });
  steps.step(1, [&engine, spring, twin]() {
    const float diff = glm::length(nodeWorldPos(engine, spring.id(), "Tip") - nodeWorldPos(engine, twin.id(), "Tip"));
    CHECK(diff < 0.01f);
  });
  for (int i = 0; i < 20; ++i) {
    steps.step(1, [spring, twin]() mutable {
      spring.setPosition(spring.position() + glm::vec3(3.0f / 60.0f, 0.0f, 0.0f));
      twin.setPosition(twin.position() + glm::vec3(3.0f / 60.0f, 0.0f, 0.0f));
    });
  }
  steps.step(1, [&engine, spring, twin]() mutable {
    CHECK(glm::length(nodeWorldPos(engine, spring.id(), "Tip") - nodeWorldPos(engine, twin.id(), "Tip")) > 0.05f);
    spring.resetSpringBones();
  });
  steps.step(1, [&engine, spring, twin]() {
    const float diff = glm::length(nodeWorldPos(engine, spring.id(), "Tip") - nodeWorldPos(engine, twin.id(), "Tip"));
    CHECK(diff < 0.01f);
  });
}

TEST_CASE(spring_bones_hold_while_paused) {
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  spring.setRotation(glm::vec3(0, 0, 90));
  spring.setSpringBones(tentacleSprings(0.2f, 0.3f, glm::vec3(0.0f, -1.0f, 0.0f)));
  engine.get<Animator>(spring.id()).playing = false;
  auto prevTip = std::make_shared<glm::vec3>(0.0f);
  auto stepBefore = std::make_shared<float>(0.0f);
  auto pausedJoints = std::make_shared<std::vector<glm::mat4>>();
  auto pausedTip = std::make_shared<glm::vec3>(0.0f);

  steps.seconds(0.3f, [&engine, spring, prevTip]() { *prevTip = nodeWorldPos(engine, spring.id(), "Tip"); });
  steps.step(1, [&engine, spring, prevTip, stepBefore, pausedJoints, pausedTip]() {
    *pausedTip = nodeWorldPos(engine, spring.id(), "Tip");
    *stepBefore = glm::length(*pausedTip - *prevTip);
    engine.editing().pause();
    *pausedJoints = *animationSystem(engine).getJointMatrices(spring.id());
    for (int i = 0; i < 5; ++i) {
      animationSystem(engine).update(0.0f);
      const auto &now = *animationSystem(engine).getJointMatrices(spring.id());
      CHECK_EQ(now.size(), pausedJoints->size());
      for (size_t j = 0; j < now.size(); ++j)
        for (int c = 0; c < 4; ++c)
          CHECK_NEAR(glm::length(now[j][c] - (*pausedJoints)[j][c]), 0.0f, 1e-6f);
    }
    engine.editing().resume();
  });
  steps.step(1, [&engine, spring, pausedTip, stepBefore]() {
    const float stepAfter = glm::length(nodeWorldPos(engine, spring.id(), "Tip") - *pausedTip);
    CHECK(stepAfter <= *stepBefore * 1.5f + 0.01f);
  });
}

TEST_CASE(spring_bones_same_at_every_rate) {
  // Part A: detailBySize with a far camera (posed ~15 Hz): finite and lengths kept
  animationSystem(engine).setDetailBySize(true);
  animationSystem(engine).setView({glm::vec3(0, 0, 200), 1.5f, 1.0f});
  GameEntity farTentacle = engine.create("FarTentacle", Desc(kTentacle).at(0, 4, 0));
  farTentacle.setRotation(glm::vec3(0, 0, 90));
  farTentacle.setSpringBones(tentacleSprings(0.4f, 0.35f, glm::vec3(0.0f, -1.0f, 0.0f)));

  steps.seconds(1.0f, [&engine, farTentacle]() {
    CHECK(allJointsFinite(engine, farTentacle.id()));
    checkTentacleLengths(engine, farTentacle.id());
  });

  // Part B: one banner released from a tilt and posed every 1/60 s (one step each), then the same release posed every
  // 4/60 s (four steps each), compared at the same moments while it still swings, not after it has settled
  steps.step(1, [&engine]() {
    auto &anim = animationSystem(engine);
    anim.setDetailBySize(false);
    GameEntity banner = engine.create("Banner", Desc(kBanner).at(0, 3, 0));
    banner.setRotation(glm::vec3(0, 0, 40));
    banner.setSpringBones(bannerSprings(0.8f, 0.2f, glm::vec3(0.0f, -1.0f, 0.0f)));
    anim.update(0.0f); // starts on the animated pose
    const glm::vec3 start = nodeWorldPos(engine, banner.id(), "banner_4");
    std::vector<glm::vec3> fast;
    for (int i = 1; i <= 32; ++i) {
      anim.update(1.0f / 60.0f);
      if (i % 4 == 0)
        fast.push_back(nodeWorldPos(engine, banner.id(), "banner_4"));
    }
    banner.resetSpringBones();
    anim.update(0.0f); // back on the animated pose, at rest
    CHECK_NEAR(glm::length(nodeWorldPos(engine, banner.id(), "banner_4") - start), 0.0f, 1e-4f);
    float most = 0.0f, travelled = 0.0f;
    for (size_t sample = 0; sample < fast.size(); ++sample) {
      anim.update(4.0f / 60.0f);
      most = std::max(most, glm::length(nodeWorldPos(engine, banner.id(), "banner_4") - fast[sample]));
      travelled = std::max(travelled, glm::length(fast[sample] - start));
    }
    CHECK(travelled > 0.1f); // it really swung during the comparison
    CHECK(most < 0.005f);
  });
}

// A chain whose root lies inside another chain takes over its own branch: with the same settings as the outer chain
// the banner swings exactly as with the outer chain alone (before, the branch was simulated twice and hung from the
// animated root instead of the swinging one)
TEST_CASE(spring_bones_nested_chain_simulated_once) {
  GameEntity single = engine.create("Single", Desc(kBanner).at(0, 3, 0));
  GameEntity innerFirst = engine.create("InnerFirst", Desc(kBanner).at(0, 3, 0));
  GameEntity innerLast = engine.create("InnerLast", Desc(kBanner).at(0, 3, 0));
  const SpringBones outerOnly = bannerSprings(0.6f, 0.3f, glm::vec3(0.5f, -1.0f, 0.0f));
  single.setSpringBones(outerOnly);
  SpringChain inner = outerOnly.chains[0];
  inner.root = "banner_2";
  SpringBones first = outerOnly, last = outerOnly;
  first.chains.insert(first.chains.begin(), inner); // the outer one must still run first
  last.chains.push_back(inner);
  innerFirst.setSpringBones(first);
  innerLast.setSpringBones(last);
  for (int f = 0; f < 20; ++f)
    steps.step(1, [single, innerFirst, innerLast]() {
      for (GameEntity e : {single, innerFirst, innerLast})
        e.setPosition(e.position() + glm::vec3(0.05f, 0.0f, 0.02f));
    });
  steps.step(1, [&engine, single, innerFirst, innerLast]() {
    CHECK(allJointsFinite(engine, innerLast.id()));
    CHECK(maxJointDiff(engine, single.id(), innerFirst.id()) < 1e-4f);
    CHECK(maxJointDiff(engine, single.id(), innerLast.id()) < 1e-4f);
  });
}

TEST_CASE(spring_bones_parallel_matches_serial) {
  static constexpr int kCount = 64; // static: MSVC will not use a local constexpr in a lambda without a capture
  auto entities = std::make_shared<std::vector<GameEntity>>();
  auto serialJoints = std::make_shared<std::vector<std::vector<glm::mat4>>>();
  entities->reserve(kCount);
  animationSystem(engine).setParallel(false);
  for (int i = 0; i < kCount; ++i) {
    GameEntity e = engine.create("B" + std::to_string(i), Desc(kBanner).at(static_cast<float>(i) * 1.5f, 3.0f, 0.0f));
    e.setSpringBones(bannerSprings(0.6f + 0.02f * static_cast<float>(i % 10), 0.35f, glm::vec3(0.2f, -1.0f, 0.0f)));
    entities->push_back(e);
  }
  steps.step(2, []() {});
  for (int f = 0; f < 15; ++f) {
    steps.step(1, [entities]() {
      for (int i = 0; i < kCount; ++i)
        (*entities)[i].setPosition((*entities)[i].position() + glm::vec3(0.04f, 0.0f, 0.01f));
    });
  }
  steps.step(1, [&engine, entities, serialJoints]() {
    serialJoints->reserve(kCount);
    for (const GameEntity &e : *entities)
      serialJoints->push_back(*animationSystem(engine).getJointMatrices(e.id()));
    // Reset all entities back to start and run the exact same motion in parallel
    animationSystem(engine).setParallel(true);
    for (int i = 0; i < kCount; ++i) {
      (*entities)[i].setPosition(glm::vec3(static_cast<float>(i) * 1.5f, 3.0f, 0.0f));
      (*entities)[i].resetSpringBones();
    }
  });
  steps.step(2, []() {});
  for (int f = 0; f < 15; ++f) {
    steps.step(1, [entities]() {
      for (int i = 0; i < kCount; ++i)
        (*entities)[i].setPosition((*entities)[i].position() + glm::vec3(0.04f, 0.0f, 0.01f));
    });
  }
  steps.step(1, [&engine, entities, serialJoints]() {
    for (int i = 0; i < kCount; ++i) {
      const auto &par = *animationSystem(engine).getJointMatrices((*entities)[i].id());
      const auto &ser = (*serialJoints)[i];
      CHECK_EQ(ser.size(), par.size());
      for (size_t j = 0; j < ser.size(); ++j)
        for (int c = 0; c < 4; ++c)
          CHECK_NEAR(glm::length(ser[j][c] - par[j][c]), 0.0f, 1e-6f);
    }
  });
}

TEST_CASE(spring_bones_ignore_missing_bones_with_a_warning) {
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 4, 3));
  spring.setRotation(glm::vec3(0, 0, 90));
  twin.setRotation(glm::vec3(0, 0, 90));
  engine.getComponentManager().addInPlace<Animator>(twin.id()).playing = false;
  SpringBones sb;
  SpringChain badChain;
  badChain.root = "DoesNotExist";
  sb.chains.push_back(badChain);
  SpringChain goodChain;
  goodChain.root = "Joint0";
  goodChain.stiffness = 0.2f;
  goodChain.gravity = glm::vec3(0.0f, -1.0f, 0.0f);
  sb.chains.push_back(goodChain);
  SpringCollider badCol;
  badCol.bone = "AlsoMissing";
  sb.colliders.push_back(badCol);
  spring.setSpringBones(sb);
  engine.get<Animator>(spring.id()).playing = false;
  steps.seconds(0.8f, [&engine, spring, twin]() {
    CHECK(allJointsFinite(engine, spring.id()));
    const float sy = nodeWorldPos(engine, spring.id(), "Tip").y;
    const float ty = nodeWorldPos(engine, twin.id(), "Tip").y;
    CHECK(sy < ty - 0.1f);
  });
}

TEST_CASE(spring_bones_survive_save_and_load) {
  const std::string folder = testing::tempDir("spring_bones");
  const std::string tempScene = folder + "/roundtrip.json";
  const std::string badScene = folder + "/bad.json";

  GameEntity banner = engine.create("Banner", Desc(kBanner).at(0, 3, 0));
  SpringBones sb;
  sb.weight = 0.75f;
  SpringChain c;
  c.root = "banner_root";
  c.stiffness = 1.5f;
  c.drag = 0.3f;
  c.gravity = glm::vec3(0.1f, -1.2f, 0.0f);
  c.radius = 0.03f;
  c.enabled = true;
  sb.chains.push_back(c);
  SpringCollider col;
  col.bone = "banner_root";
  col.offset = glm::vec3(0.0f, -0.5f, 0.2f);
  col.tail = glm::vec3(0.0f, -0.8f, 0.2f);
  col.radius = 0.18f;
  sb.colliders.push_back(col);
  banner.setSpringBones(sb);
  CHECK(testing::saveWholeScene(engine, tempScene));

  engine.loadScene(tempScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "roundtrip scene to load", 300);
  steps.step(1, [&engine, badScene]() {
    GameEntity loaded = engine.find("Banner");
    CHECK(loaded.valid());
    CHECK(engine.has<SpringBones>(loaded.id()));
    const SpringBones &saved = engine.get<SpringBones>(loaded.id());
    CHECK_NEAR(saved.weight, 0.75f, 1e-5f);
    CHECK_EQ(saved.chains.size(), static_cast<size_t>(1));
    CHECK_EQ(saved.chains[0].root, std::string("banner_root"));
    CHECK_NEAR(saved.chains[0].stiffness, 1.5f, 1e-5f);
    CHECK_NEAR(saved.chains[0].drag, 0.3f, 1e-5f);
    CHECK_NEAR(saved.chains[0].gravity, glm::vec3(0.1f, -1.2f, 0.0f), 1e-5f);
    CHECK_NEAR(saved.chains[0].radius, 0.03f, 1e-5f);
    CHECK_EQ(saved.colliders.size(), static_cast<size_t>(1));
    CHECK_EQ(saved.colliders[0].bone, std::string("banner_root"));
    CHECK_NEAR(saved.colliders[0].offset, glm::vec3(0.0f, -0.5f, 0.2f), 1e-5f);
    CHECK_NEAR(saved.colliders[0].tail, glm::vec3(0.0f, -0.8f, 0.2f), 1e-5f);
    CHECK_NEAR(saved.colliders[0].radius, 0.18f, 1e-5f);

    std::ofstream out(badScene);
    out << R"({
      "format": "keep-scene",
      "version": 2,
      "entities": [
        {
          "name": "BadStiffness",
          "components": {
            "Transform": {},
            "SpringBones": { "chains": [ { "root": "banner_root", "stiffness": "high" } ] }
          }
        },
        {
          "name": "BadChains",
          "components": {
            "Transform": {},
            "SpringBones": { "chains": 3 }
          }
        },
        {
          "name": "BadWeight",
          "components": {
            "Transform": {},
            "SpringBones": { "weight": "x" }
          }
        }
      ]
    })";
    out.close();
    engine.loadScene(badScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "bad scene to load", 300);
  steps.step(1, [&engine]() {
    GameEntity bad1 = engine.find("BadStiffness");
    GameEntity bad2 = engine.find("BadChains");
    GameEntity bad3 = engine.find("BadWeight");
    CHECK(bad1.valid());
    CHECK(bad2.valid());
    CHECK(bad3.valid());
    CHECK(!engine.has<SpringBones>(bad1.id()));
    CHECK(!engine.has<SpringBones>(bad2.id()));
    CHECK(!engine.has<SpringBones>(bad3.id()));
  });
}

TEST_CASE(spring_bones_with_ragdoll) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40).body(BodyType::Static));
  GameEntity body = engine.create("Knight", Desc().at(0, 1.0f, 0).character());
  GameEntity model = engine.create("KnightModel", Desc(kKnight).at(0, 0.1f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator(kFootIK);

  SpringBones sb;
  SpringChain c;
  c.root = "chest";
  c.stiffness = 1.0f;
  c.drag = 0.4f;
  sb.chains.push_back(c);
  model.setSpringBones(sb);

  steps.seconds(0.2f, [model]() mutable { CHECK(model.ragdoll(true)); });
  steps.seconds(0.6f, [&engine, model]() {
    CHECK(model.isRagdoll());
    CHECK(allJointsFinite(engine, model.id()));
  });
}

TEST_CASE(spring_bones_nan_collider_offset_stays_finite) {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  spring.setRotation(glm::vec3(0, 0, 90));
  SpringBones sb = tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.0f, 0.0f));
  SpringCollider col;
  col.bone = "Joint0";
  col.offset = glm::vec3(nan, 0.0f, 0.0f);
  col.tail = glm::vec3(0.0f, nan, 0.0f);
  col.radius = 0.3f;
  sb.colliders.push_back(col);
  spring.setSpringBones(sb);
  steps.seconds(0.5f, [&engine, spring]() {
    CHECK(allJointsFinite(engine, spring.id()));
    checkTentacleLengths(engine, spring.id());
  });
}

TEST_CASE(spring_bones_weight_blends_between_animated_and_simulated) {
  GameEntity animated = engine.create("Animated", Desc(kTentacle).at(0, 4, 0));
  GameEntity zero = engine.create("Zero", Desc(kTentacle).at(0, 4, 0));
  GameEntity half = engine.create("Half", Desc(kTentacle).at(0, 4, 0));
  GameEntity full = engine.create("Full", Desc(kTentacle).at(0, 4, 0));
  for (GameEntity e : {animated, zero, half, full})
    e.setRotation(glm::vec3(0, 0, 90));
  engine.getComponentManager().addInPlace<Animator>(animated.id()).playing = false;

  SpringBones sb0 = tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.5f, 0.0f));
  sb0.weight = 0.0f;
  zero.setSpringBones(sb0);
  engine.get<Animator>(zero.id()).playing = false;

  SpringBones sbHalf = tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.5f, 0.0f));
  sbHalf.weight = 0.5f;
  half.setSpringBones(sbHalf);
  engine.get<Animator>(half.id()).playing = false;

  SpringBones sbFull = tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.5f, 0.0f));
  sbFull.weight = 1.0f;
  full.setSpringBones(sbFull);
  engine.get<Animator>(full.id()).playing = false;

  steps.seconds(0.8f, [&engine, animated, zero, half, full]() {
    CHECK_NEAR(maxJointDiff(engine, animated.id(), zero.id()), 0.0f, 1e-5f);
    const float animY = nodeWorldPos(engine, animated.id(), "Tip").y;
    const float halfY = nodeWorldPos(engine, half.id(), "Tip").y;
    const float fullY = nodeWorldPos(engine, full.id(), "Tip").y;
    CHECK(fullY < animY - 0.1f);
    CHECK(halfY < animY - 0.02f);
    CHECK(halfY > fullY + 0.02f);
  });
}

TEST_CASE(spring_bones_reset_on_large_dt) {
  steps.step(1, [&engine]() {
    auto &anim = animationSystem(engine);
    anim.setDetailBySize(false);
    GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
    GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 4, 0));
    spring.setRotation(glm::vec3(0, 0, 90));
    twin.setRotation(glm::vec3(0, 0, 90));
    engine.getComponentManager().addInPlace<Animator>(twin.id()).playing = false;
    spring.setSpringBones(tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.5f, 0.0f)));
    engine.get<Animator>(spring.id()).playing = false;

    for (int i = 0; i < 30; ++i)
      anim.update(1.0f / 60.0f);
    CHECK(glm::length(nodeWorldPos(engine, spring.id(), "Tip") - nodeWorldPos(engine, twin.id(), "Tip")) > 0.1f);

    // dt > 0.25 resets to the animated pose
    anim.update(0.3f);
    CHECK_NEAR(glm::length(nodeWorldPos(engine, spring.id(), "Tip") - nodeWorldPos(engine, twin.id(), "Tip")), 0.0f,
               1e-3f);
  });
}

TEST_CASE(spring_bones_duplicate_root_first_chain_wins) {
  GameEntity firstOnly = engine.create("FirstOnly", Desc(kTentacle).at(0, 4, 0));
  GameEntity duplicate = engine.create("Duplicate", Desc(kTentacle).at(0, 4, 0));
  firstOnly.setRotation(glm::vec3(0, 0, 90));
  duplicate.setRotation(glm::vec3(0, 0, 90));

  SpringBones sb1 = tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.0f, 0.0f));
  firstOnly.setSpringBones(sb1);

  SpringBones sbDup = sb1;
  SpringChain second;
  second.root = "Joint0";
  second.stiffness = 10.0f;
  second.drag = 0.9f;
  second.gravity = glm::vec3(0.0f, 5.0f, 0.0f);
  sbDup.chains.push_back(second);
  duplicate.setSpringBones(sbDup);

  steps.seconds(
      0.6f, [&engine, firstOnly, duplicate]() { CHECK(maxJointDiff(engine, firstOnly.id(), duplicate.id()) < 1e-4f); });
}

TEST_CASE(spring_bones_are_pushed_out_of_capsule_colliders) {
  const glm::vec3 capA(-0.6f, 2.25f, -0.5f);
  const glm::vec3 capB(-0.6f, 2.25f, 0.5f);
  const float colliderRadius = 0.6f;
  const float chainRadius = 0.05f;
  GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
  spring.setRotation(glm::vec3(0, 0, 90));
  SpringBones sb = tentacleSprings(0.1f, 0.3f, glm::vec3(0.0f, -2.0f, 0.0f), chainRadius);
  SpringCollider col;
  col.bone = "Joint0";
  col.offset = capA;
  col.tail = capB;
  col.radius = colliderRadius;
  sb.colliders.push_back(col);
  spring.setSpringBones(sb);
  steps.seconds(1.2f, [&engine, spring, capA, capB, colliderRadius, chainRadius]() {
    const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(spring.id()));
    const Skeleton &skeleton = animationOf(engine, spring.id()).skeleton;
    const int joint0 = findSkeletonNode(skeleton, "Joint0");
    const glm::mat4 joint0World = world * (*animationSystem(engine).getNodeGlobals(spring.id()))[joint0];
    const glm::vec3 a = glm::vec3(joint0World * glm::vec4(capA, 1.0f));
    const glm::vec3 b = glm::vec3(joint0World * glm::vec4(capB, 1.0f));
    const glm::vec3 tipPos = nodeWorldPos(engine, spring.id(), "Tip");
    const glm::vec3 ab = b - a;
    const float t = std::clamp(glm::dot(tipPos - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
    const glm::vec3 closest = a + ab * t;
    CHECK(glm::length(tipPos - closest) >= colliderRadius + chainRadius - 1e-3f);
  });
}

TEST_CASE(spring_bones_numeric_edit_does_not_reset_but_root_change_does) {
  steps.step(1, [&engine]() {
    auto &anim = animationSystem(engine);
    anim.setDetailBySize(false);
    GameEntity spring = engine.create("Spring", Desc(kTentacle).at(0, 4, 0));
    GameEntity twin = engine.create("Twin", Desc(kTentacle).at(0, 4, 0));
    spring.setRotation(glm::vec3(0, 0, 90));
    twin.setRotation(glm::vec3(0, 0, 90));
    engine.getComponentManager().addInPlace<Animator>(twin.id()).playing = false;
    spring.setSpringBones(tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.5f, 0.0f)));
    engine.get<Animator>(spring.id()).playing = false;

    for (int i = 0; i < 30; ++i)
      anim.update(1.0f / 60.0f);
    const float dropBefore = nodeWorldPos(engine, twin.id(), "Tip").y - nodeWorldPos(engine, spring.id(), "Tip").y;
    CHECK(dropBefore > 0.1f);

    // Changing stiffness alone must not reset the Verlet state
    engine.get<SpringBones>(spring.id()).chains[0].stiffness = 0.25f;
    anim.update(1.0f / 60.0f);
    const float dropAfterNumeric =
        nodeWorldPos(engine, twin.id(), "Tip").y - nodeWorldPos(engine, spring.id(), "Tip").y;
    CHECK(dropAfterNumeric > 0.1f);

    // Changing root resets the simulation back to the animated pose
    engine.get<SpringBones>(spring.id()).chains[0].root = "Joint1";
    anim.update(1.0f / 60.0f);
    const float dropAfterRoot = nodeWorldPos(engine, twin.id(), "Tip").y - nodeWorldPos(engine, spring.id(), "Tip").y;
    CHECK_NEAR(dropAfterRoot, 0.0f, 1e-3f);
  });
}

TEST_CASE(spring_bones_mirrored_entity_hangs_with_gravity) {
  GameEntity spring = engine.create("Mirrored", Desc(kTentacle).at(0, 4, 0));
  GameEntity twin = engine.create("MirroredTwin", Desc(kTentacle).at(0, 4, 3));
  spring.setRotation(glm::vec3(0, 0, 90));
  twin.setRotation(glm::vec3(0, 0, 90));
  spring.setScale(glm::vec3(-1.0f, 1.0f, 1.0f));
  twin.setScale(glm::vec3(-1.0f, 1.0f, 1.0f));
  engine.getComponentManager().addInPlace<Animator>(twin.id()).playing = false;
  spring.setSpringBones(tentacleSprings(0.2f, 0.4f, glm::vec3(0.0f, -1.0f, 0.0f)));
  engine.get<Animator>(spring.id()).playing = false;
  steps.seconds(0.8f, [&engine, spring, twin]() {
    CHECK(allJointsFinite(engine, spring.id()));
    CHECK(nodeWorldPos(engine, spring.id(), "Tip").y < nodeWorldPos(engine, twin.id(), "Tip").y - 0.1f);
    checkTentacleLengths(engine, spring.id());
  });
}
