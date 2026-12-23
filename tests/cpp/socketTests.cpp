// Bone sockets: an entity that follows a bone of an animated model (Parent::bone, GameEntity::attachTo), and the
// per-part visibility that goes with them (a sword in the model's file is hidden, a separate one hangs from the hand).
// The model is models/tentacle/tentacle.glb: a chain of joints "Joint0".."Joint3" swaying in its "Sway" clip, and a
// cube "Tip" hanging from the last joint. The Lua side is tests/lua/sockets.lua.

#include "components/hitbox.h"
#include "components/model.h"
#include "components/parent.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

namespace {

// Runs `fn` on each of the next `frames` frames (Steps::step runs its action once, that many frames on)
template <typename Fn> void everyFrame(testing::Steps &steps, int frames, Fn fn) {
  auto count = std::make_shared<int>(0);
  steps.until(
      [count, frames, fn]() mutable {
        fn();
        return ++*count >= frames;
      },
      "the frames to pass", frames + 5);
}
const std::string kModel = "models/tentacle/tentacle.glb";
const std::string kKnight = "models/knight/knight.glb";

const MeshAnimation &animationOf(Engine &engine, Entity entity) {
  const Model &model = engine.get<Model>(entity);
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

glm::mat4 worldMatrix(Engine &engine, Entity entity) {
  return TransformSystem::calculateModelMatrix(engine.get<Transform>(entity));
}

// Where a joint of the model is in the world this frame, worked out from the joint matrices that skin the mesh (a path
// of its own: the sockets read the node matrices the animation system keeps)
glm::mat4 jointWorld(Engine &engine, Entity model, const std::string &name) {
  const Skeleton &skeleton = animationOf(engine, model).skeleton;
  const std::vector<glm::mat4> *joints = engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(model);
  if (!joints)
    return glm::mat4(1.0f);
  for (size_t j = 0; j < skeleton.jointNodes.size() && j < joints->size(); ++j)
    if (skeleton.nodes[skeleton.jointNodes[j]].name == name)
      return worldMatrix(engine, model) * (*joints)[j] * glm::inverse(skeleton.inverseBind[j]);
  return glm::mat4(1.0f);
}

bool matricesNear(const glm::mat4 &a, const glm::mat4 &b, float epsilon) {
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 3; ++r)
      if (std::fabs(a[c][r] - b[c][r]) > epsilon)
        return false;
  return true;
}

glm::mat4 localMatrix(glm::vec3 offset, glm::vec3 rotation = glm::vec3(0.0f), glm::vec3 scale = glm::vec3(1.0f)) {
  return TransformSystem::calculateModelMatrix(Transform(offset, rotation, scale));
}

GameEntity swaying(Engine &engine, glm::vec3 at = glm::vec3(0.0f), glm::vec3 rotation = glm::vec3(0.0f),
                   float scale = 1.0f) {
  GameEntity model = engine.create("Tentacle", Desc(kModel).at(at.x, at.y, at.z).size(scale));
  model.setRotation(rotation);
  model.play("Sway", 0.0f, true);
  return model;
}

std::string readFile(const std::string &path) {
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

// How many pixels of a screenshot look purple (the tentacle's tube) and yellow (its tip), classed loosely: the lights
// shade both
struct Colors {
  int purple = 0, yellow = 0;
};
Colors countColors(const std::string &bmpPath) {
  Colors counts;
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return counts;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (!rgba)
    return counts;
  for (int y = 0; y < rgba->h; ++y) {
    const uint8_t *row = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch;
    for (int x = 0; x < rgba->w; ++x) {
      const int r = row[x * 4], g = row[x * 4 + 1], b = row[x * 4 + 2];
      if (b > g + 15 && r > g && b >= r)
        ++counts.purple;
      else if (r > 150 && g > 100 && b + 60 < g)
        ++counts.yellow;
    }
  }
  SDL_DestroySurface(rgba);
  return counts;
}

void shoot(Engine &engine, testing::Steps &steps, const std::string &file, std::shared_ptr<Colors> into) {
  steps.step(3, [&engine, file]() { engine.captureScreenshot(file, 0.0f, false); });
  steps.step(2, [file, into]() { *into = countColors(file); });
}

void lightAndCamera(Engine &engine) {
  Light sun = Light::directional(glm::vec3(0.0f, -1.0f, -0.5f), glm::vec3(1.0f), 1.2f);
  engine.entities().create("Sun").withLight(sun).build();
}
} // namespace

TEST_CASE(socket_follows_the_animated_bone_over_the_frames) {
  GameEntity model = swaying(engine, glm::vec3(1.0f, 0.0f, 2.0f), glm::vec3(0.0f, 30.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  CHECK(ball.attachTo(model, "Joint3"));
  CHECK_EQ(ball.attachedBone(), std::string("Joint3"));
  CHECK(ball.parent() == model);
  auto first = std::make_shared<glm::vec3>(0.0f);
  auto travelled = std::make_shared<float>(0.0f);
  steps.step(3, []() {});
  steps.step(1, [ball, first]() { *first = ball.position(); });
  everyFrame(steps, 90, [&engine, model, ball, first, travelled]() {
    const glm::mat4 bone = jointWorld(engine, model.id(), "Joint3");
    CHECK_NEAR(glm::distance(ball.position(), glm::vec3(bone[3])), 0.0f, 1e-3f);
    *travelled = std::max(*travelled, glm::distance(ball.position(), *first));
  });
  steps.step(1, [travelled]() { CHECK(*travelled > 0.05f); }); // the bone really moved, and the ball went with it
}

TEST_CASE(socket_offset_and_rotation_are_in_the_bones_space) {
  GameEntity model = swaying(engine, glm::vec3(0.0f, 0.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  AttachOptions options;
  options.offset = glm::vec3(0.25f, 0.5f, -0.1f);
  options.rotation = glm::vec3(0.0f, 90.0f, 20.0f);
  options.scale = glm::vec3(0.5f);
  CHECK(ball.attachTo(model, "Joint2", options));
  steps.step(2, []() {});
  everyFrame(steps, 60, [&engine, model, ball, options]() {
    const glm::mat4 expected =
        jointWorld(engine, model.id(), "Joint2") * localMatrix(options.offset, options.rotation, *options.scale);
    CHECK(matricesNear(worldMatrix(engine, ball.id()), expected, 2e-3f));
  });
}

TEST_CASE(socket_on_a_scaled_and_rotated_model) {
  GameEntity model = swaying(engine, glm::vec3(-2.0f, 1.0f, 3.0f), glm::vec3(10.0f, 140.0f, -15.0f), 2.0f);
  GameEntity ball = engine.create("Ball", Desc("sphere"));
  AttachOptions options;
  options.offset = glm::vec3(0.1f, 0.2f, 0.0f);
  options.rotation = glm::vec3(0.0f, 45.0f, 0.0f);
  CHECK(ball.attachTo(model, "Joint3", options));
  steps.step(2, []() {});
  everyFrame(steps, 60, [&engine, model, ball, options]() {
    const glm::mat4 expected = jointWorld(engine, model.id(), "Joint3") * localMatrix(options.offset, options.rotation);
    CHECK(matricesNear(worldMatrix(engine, ball.id()), expected, 3e-3f));
    // It keeps its own size inside the bone, so it is as big as the scaled model makes it
    CHECK_NEAR(ball.scale(), glm::vec3(2.0f), 1e-3f);
  });
}

TEST_CASE(socket_keep_world_stays_where_it_was_and_then_follows) {
  GameEntity model = swaying(engine, glm::vec3(0.0f, 0.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").at(0.7f, 1.4f, 0.3f).size(0.3f));
  steps.step(20, []() {});
  auto relative = std::make_shared<glm::mat4>(1.0f);
  steps.step(1, [&engine, model, ball, relative]() mutable {
    const glm::vec3 where = ball.position();
    AttachOptions options;
    options.keepWorld = true;
    CHECK(ball.attachTo(model, "Joint3", options));
    CHECK_NEAR(ball.position(), where, 1e-4f); // it did not snap to the bone
    CHECK_NEAR(ball.scale(), glm::vec3(0.3f), 1e-4f);
    *relative = glm::inverse(jointWorld(engine, model.id(), "Joint3")) * worldMatrix(engine, ball.id());
  });
  everyFrame(steps, 60, [&engine, model, ball, relative]() {
    // Its place relative to the bone stays what it was when it was attached
    const glm::mat4 now = glm::inverse(jointWorld(engine, model.id(), "Joint3")) * worldMatrix(engine, ball.id());
    CHECK(matricesNear(now, *relative, 3e-3f));
  });
}

TEST_CASE(socket_detach_keeps_its_place_in_the_world) {
  GameEntity model = swaying(engine);
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  CHECK(ball.attachTo(model, "Joint3"));
  auto where = std::make_shared<glm::vec3>(0.0f);
  steps.step(25, []() {});
  steps.step(1, [ball, where]() mutable {
    *where = ball.position();
    ball.detach();
    CHECK_EQ(ball.attachedBone(), std::string(""));
    CHECK(!ball.parent().valid());
  });
  everyFrame(steps, 40,
             [ball, where]() { CHECK_NEAR(ball.position(), *where, 1e-4f); }); // the bone moves on, it does not
}

TEST_CASE(socket_attaching_to_another_parent_or_bone_replaces_the_link) {
  GameEntity model = swaying(engine);
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  CHECK(ball.attachTo(model, "Joint1"));
  CHECK(ball.attachTo(model, "Joint3"));
  CHECK_EQ(ball.attachedBone(), std::string("Joint3"));
  GameEntity other = engine.create("Other", Desc("box").at(4, 0, 0));
  CHECK(ball.setParent(other)); // a plain child again: no bone
  CHECK_EQ(ball.attachedBone(), std::string(""));
  CHECK(ball.parent() == other);
}

TEST_CASE(socket_to_the_first_animated_model_below_the_target) {
  // The knight's capsule has the model as a child: the capsule is a fine target, the bone is the model's
  GameEntity body = engine.create("Body", Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create("Body Model", Desc(kKnight).at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  GameEntity sword = engine.create("Sword", Desc());
  CHECK(sword.attachTo(body, "handslot.r"));
  CHECK(sword.parent() == model);
  CHECK_EQ(sword.attachedBone(), std::string("handslot.r"));
  const std::vector<std::string> bones = body.bones();
  CHECK(std::find(bones.begin(), bones.end(), "handslot.l") != bones.end());
  CHECK(std::find(bones.begin(), bones.end(), "handslot.r") != bones.end());
  // The hand is not at the model's feet, and a bone that is not there attaches nothing
  CHECK(sword.position().y > 0.4f);
  GameEntity other = engine.create("Other", Desc());
  CHECK(!other.attachTo(body, "no such bone"));
  CHECK_EQ(other.attachedBone(), std::string(""));
  GameEntity plain = engine.create("Plain", Desc("box"));
  CHECK(!other.attachTo(plain, "handslot.r")); // a model with no skeleton
  CHECK(!other.attachTo(body, ""));
}

TEST_CASE(socket_created_with_the_entity_and_in_a_description) {
  GameEntity model = swaying(engine, glm::vec3(0.0f, 0.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f).socket(model.id(), "Joint3").at(0.0f, 0.3f, 0.0f));
  CHECK_EQ(ball.attachedBone(), std::string("Joint3"));
  const Entity built = engine.entities().create("Built").withTransform(glm::vec3(0.0f, 0.3f, 0.0f)).build();
  CHECK_EQ(engine.entity(built).attachedBone(), std::string(""));
  const Entity viaBuilder =
      engine.entities().create("Builder").withTransform(glm::vec3(0.0f)).withSocket(model.id(), "Joint2").build();
  CHECK_EQ(engine.entity(viaBuilder).attachedBone(), std::string("Joint2"));
  steps.step(3, []() {});
  everyFrame(steps, 30, [&engine, model, ball]() {
    const glm::mat4 expected = jointWorld(engine, model.id(), "Joint3") *
                               localMatrix(glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f), glm::vec3(0.2f));
    CHECK(matricesNear(worldMatrix(engine, ball.id()), expected, 2e-3f));
  });
}

TEST_CASE(socket_children_of_a_socketed_entity_follow_it) {
  GameEntity model = swaying(engine);
  GameEntity holder = engine.create("Holder", Desc());
  GameEntity gem = engine.create("Gem", Desc("sphere").size(0.1f));
  gem.setParent(holder);
  gem.setPosition(glm::vec3(0.0f, 0.6f, 0.0f));
  steps.step(2, []() {}); // the gem's place relative to the holder is worked out
  steps.step(1, [holder, model]() mutable { CHECK(holder.attachTo(model, "Joint3")); });
  steps.step(3, []() {});
  everyFrame(steps, 60, [&engine, model, holder, gem]() {
    CHECK(matricesNear(worldMatrix(engine, holder.id()), jointWorld(engine, model.id(), "Joint3"), 2e-3f));
    // Its place relative to the holder never changes
    const glm::vec3 inHolder =
        glm::vec3(glm::inverse(worldMatrix(engine, holder.id())) * glm::vec4(gem.position(), 1.0f));
    CHECK_NEAR(inHolder, glm::vec3(0.0f, 0.6f, 0.0f), 2e-3f);
  });
}

TEST_CASE(socket_dies_with_the_model_it_hangs_from) {
  // A child goes with its parent (see destroyEntity), and the model is the socket's parent
  GameEntity body = engine.create("Body", Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create("Body Model", Desc(kKnight).at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  GameEntity sword = engine.create("Sword", Desc());
  CHECK(sword.attachTo(body, "handslot.r"));
  steps.step(5, []() {});
  steps.step(1, [body, model, sword]() mutable {
    body.destroy();
    CHECK(!model.valid());
    CHECK(!sword.valid());
  });
  steps.step(3, []() {});
}

TEST_CASE(socket_survives_its_model_losing_the_skeleton) {
  GameEntity model = swaying(engine);
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  CHECK(ball.attachTo(model, "Joint3"));
  steps.step(5, []() {});
  steps.step(1, [&engine, model]() { engine.removeComponent<Model>(model.id()); });
  everyFrame(steps, 5, [ball, model]() {
    CHECK(ball.valid());
    CHECK(ball.parent() == model);
    CHECK(std::isfinite(ball.position().x) && std::isfinite(ball.position().y) && std::isfinite(ball.position().z));
  });
}

TEST_CASE(socket_missing_bone_in_a_scene_warns_once_and_sits_on_the_parent) {
  const std::string file = testing::tempDir("socket_missing") + "/scene.json";
  GameEntity model = swaying(engine, glm::vec3(3.0f, 1.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  CHECK(ball.attachTo(model, "Joint3"));
  CHECK(testing::saveWholeScene(engine, file));
  std::string text = readFile(file);
  const size_t at = text.find("\"bone\": \"Joint3\"");
  CHECK(at != std::string::npos);
  if (at == std::string::npos)
    return;
  text.replace(at, std::string("\"bone\": \"Joint3\"").size(), "\"bone\": \"Nope\"");
  std::ofstream(file) << text;
  ball.destroy();
  model.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  everyFrame(steps, 30, [&engine]() {
    GameEntity loaded = engine.find("Ball");
    CHECK(loaded.valid());
    if (!loaded.valid())
      return;
    const Parent &link = engine.get<Parent>(loaded.id());
    CHECK_EQ(link.cachedNode, -1);
    CHECK(link.warnedMissingBone); // the warning is raised once, when the bone is looked up (not every frame)
    // It follows the model's own origin instead
    CHECK(glm::distance(loaded.position(), engine.find("Tentacle").position()) < 1.0f);
  });
}

TEST_CASE(socket_is_saved_and_loaded_with_the_scene) {
  const std::string file = testing::tempDir("socket_scene") + "/scene.json";
  GameEntity model = swaying(engine, glm::vec3(1.0f, 0.0f, -1.0f), glm::vec3(0.0f, 70.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  AttachOptions options;
  options.offset = glm::vec3(0.1f, 0.2f, 0.3f);
  options.rotation = glm::vec3(0.0f, 30.0f, 0.0f);
  CHECK(ball.attachTo(model, "Joint2", options));
  CHECK(testing::saveWholeScene(engine, file));
  CHECK(readFile(file).find("\"bone\": \"Joint2\"") != std::string::npos);
  ball.destroy();
  model.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(3, []() {});
  everyFrame(steps, 40, [&engine, options]() {
    GameEntity loadedModel = engine.find("Tentacle"), loaded = engine.find("Ball");
    CHECK(loadedModel.valid() && loaded.valid());
    if (!loadedModel.valid() || !loaded.valid())
      return;
    CHECK_EQ(loaded.attachedBone(), std::string("Joint2"));
    CHECK(loaded.parent() == loadedModel);
    const glm::mat4 expected =
        jointWorld(engine, loadedModel.id(), "Joint2") * localMatrix(options.offset, options.rotation, glm::vec3(0.2f));
    CHECK(matricesNear(worldMatrix(engine, loaded.id()), expected, 3e-3f));
  });
}

TEST_CASE(socket_play_and_stop_restore_it) {
  const std::string file = testing::tempDir("socket_play") + "/scene.json";
  {
    GameEntity model = swaying(engine, glm::vec3(0.0f, 0.0f, 0.0f));
    GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
    CHECK(ball.attachTo(model, "Joint3"));
    CHECK(testing::saveWholeScene(engine, file));
    ball.destroy();
    model.destroy();
  }
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(3, [&engine]() { engine.editing().play(); });
  steps.step(5, [&engine]() {
    // While testing the game lets go of the sword
    engine.find("Ball").detach();
    CHECK_EQ(engine.find("Ball").attachedBone(), std::string(""));
  });
  steps.step(2, [&engine]() { engine.editing().stop(); });
  steps.step(5, [&engine]() {
    GameEntity ball = engine.find("Ball");
    CHECK(ball.valid());
    if (!ball.valid())
      return;
    CHECK_EQ(ball.attachedBone(), std::string("Joint3"));
    CHECK(ball.parent() == engine.find("Tentacle"));
  });
  everyFrame(steps, 20, [&engine]() {
    const GameEntity model = engine.find("Tentacle"), ball = engine.find("Ball");
    if (!model.valid() || !ball.valid())
      return;
    CHECK(glm::distance(ball.position(), glm::vec3(jointWorld(engine, model.id(), "Joint3")[3])) < 2e-3f);
  });
}

TEST_CASE(socket_survives_a_prefab_round_trip) {
  const std::string file = testing::tempDir("socket_prefab") + "/holder.json";
  GameEntity model = swaying(engine, glm::vec3(0.0f, 0.0f, 0.0f));
  GameEntity ball = engine.create("Ball", Desc("sphere").size(0.2f));
  AttachOptions options;
  options.offset = glm::vec3(0.0f, 0.4f, 0.0f);
  CHECK(ball.attachTo(model, "Joint3", options));
  steps.step(2, []() {});
  steps.step(1, [&engine, model, file]() {
    CHECK(engine.getSceneSerializer().savePrefab(model.id(), file));
    CHECK(readFile(file).find("\"bone\": \"Joint3\"") != std::string::npos);
    CHECK_EQ(engine.getSceneSerializer().instantiate(file).size(), size_t(2));
  });
  steps.step(3, []() {});
  everyFrame(steps, 20, [&engine]() {
    // Two sockets now, each on Joint3 of its own tentacle
    int sockets = 0;
    for (const GameEntity &entity : engine.findWithComponent("Parent"))
      if (entity.attachedBone() == "Joint3") {
        ++sockets;
        const GameEntity holder = entity.parent();
        CHECK(holder.valid());
        const glm::mat4 expected = jointWorld(engine, holder.id(), "Joint3") *
                                   localMatrix(glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(0.0f), glm::vec3(0.2f));
        CHECK(matricesNear(worldMatrix(engine, entity.id()), expected, 3e-3f));
      }
    CHECK_EQ(sockets, 2);
  });
}

TEST_CASE(part_visibility_hides_only_that_part_on_screen) {
  lightAndCamera(engine);
  const std::string dir = testing::tempDir("part_visibility");
  auto both = std::make_shared<Colors>(), noTip = std::make_shared<Colors>(), noTube = std::make_shared<Colors>(),
       again = std::make_shared<Colors>();
  steps.step(0, [&engine]() {
    GameEntity model = engine.create("Tentacle", Desc(kModel).at(0, 0, 0).size(2.0f));
    CHECK(model.isVisible("Tip") && model.isVisible("Tube") && model.isVisible(0) && model.isVisible(1));
  });
  shoot(engine, steps, dir + "/both.bmp", both);
  steps.step(0, [&engine]() {
    GameEntity model = engine.find("Tentacle");
    model.setVisible(false, "Tip");
    CHECK(!model.isVisible("Tip"));
    CHECK(model.isVisible("Tube"));
    CHECK(model.isVisible()); // the entity itself is still shown
  });
  shoot(engine, steps, dir + "/no_tip.bmp", noTip);
  steps.step(0, [&engine]() {
    GameEntity model = engine.find("Tentacle");
    model.setVisible(true, "Tip");
    model.setVisible(false, "Tube");
  });
  shoot(engine, steps, dir + "/no_tube.bmp", noTube);
  steps.step(0, [&engine]() { engine.find("Tentacle").setVisible(true, "Tube"); });
  shoot(engine, steps, dir + "/again.bmp", again);
  steps.step(0, [both, noTip, noTube, again]() {
    CHECK(both->yellow > 40 && both->purple > 200); // the control: both parts are drawn
    CHECK(noTip->yellow < both->yellow / 10);       // the cube is gone...
    CHECK(noTip->purple > both->purple * 8 / 10);   // ...and the tube is not
    CHECK(noTube->purple < both->purple / 10);
    CHECK(noTube->yellow > both->yellow * 8 / 10);
    CHECK(again->purple > both->purple * 9 / 10 && again->yellow > both->yellow * 9 / 10);
  });
}

TEST_CASE(part_visibility_by_index_and_survives_save_and_load) {
  const std::string file = testing::tempDir("part_visibility_scene") + "/scene.json";
  GameEntity model = engine.create("Tentacle", Desc(kModel));
  model.setVisible(false, 1);
  CHECK(!model.isVisible(1));
  CHECK(model.isVisible(0));
  CHECK(!model.isVisible(5)); // there is no part 5
  CHECK(testing::saveWholeScene(engine, file));
  CHECK(readFile(file).find("\"visible\": false") != std::string::npos);
  const Model before = engine.get<Model>(model.id());
  CHECK(before.hasHiddenParts());
  model.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(2, [&engine]() {
    GameEntity loaded = engine.find("Tentacle");
    CHECK(loaded.valid());
    if (!loaded.valid())
      return;
    CHECK(!loaded.isVisible(1));
    CHECK(loaded.isVisible(0));
    CHECK(!loaded.isVisible("Tip"));
    loaded.setVisible(true, 1);
    CHECK(!engine.get<Model>(loaded.id()).hasHiddenParts());
    // A model with every part shown writes nothing about visibility
    const std::string again = testing::tempDir("part_visibility_again") + "/scene.json";
    CHECK(testing::saveWholeScene(engine, again));
    CHECK_EQ(readFile(again).find("\"visible\""), std::string::npos);
  });
}

TEST_CASE(part_visibility_of_the_whole_entity_is_still_hidden) {
  GameEntity model = engine.create("Tentacle", Desc(kModel));
  model.setVisible(false);
  CHECK(!model.isVisible());
  CHECK(!model.isVisible(0)); // a hidden entity shows no part
  model.setVisible(true);
  CHECK(model.isVisible());
  CHECK(model.isVisible(0));
}
