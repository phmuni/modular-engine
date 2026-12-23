// Weapon hitboxes: a capsule on an entity that sweeps from where the blade was last frame to where it is now (both
// ends, translation and rotation alike), hitting each target once per swing. The blade is `start` (0,0,0) to `tip`
// (1,0,0) in these tests, pointing along +X when the entity is not turned, so rotating the entity about Y swings it
// round like a sword about the wielder. The Lua side is tests/lua/hitboxes.lua.

#include "components/hitbox.h"
#include "components/model.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/app/stateSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollDescription.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <imgui/imgui.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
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
HitboxOptions blade(float radius = 0.05f) {
  HitboxOptions options;
  options.start = glm::vec3(0.0f);
  options.tip = glm::vec3(1.0f, 0.0f, 0.0f);
  options.radius = radius;
  return options;
}

GameEntity wall(Engine &engine, const std::string &name, glm::vec3 at, glm::vec3 size = glm::vec3(0.2f, 1.0f, 0.2f)) {
  return engine.create(name, Desc("box").at(at.x, at.y, at.z).size(size.x, size.y, size.z).body(BodyType::Static));
}

std::vector<Entity> ids(const std::vector<SweepHit> &hits) {
  std::vector<Entity> found;
  for (const SweepHit &hit : hits)
    found.push_back(hit.entity.id());
  return found;
}

bool has(const std::vector<SweepHit> &hits, const GameEntity &entity) {
  const std::vector<Entity> found = ids(hits);
  return std::find(found.begin(), found.end(), entity.id()) != found.end();
}

std::string readFile(const std::string &path) {
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}
} // namespace

TEST_CASE(hitbox_a_fast_swing_hits_what_it_crossed_between_frames) {
  // Frame 1 the blade points +X, frame 2 it has turned 120 degrees (to point back and to -Z): the post sits where the
  // blade passed at 60 degrees and was never at either end
  GameEntity post = wall(engine, "Post", glm::vec3(0.35f, 1.0f, -0.6f));
  GameEntity sword = engine.create("Sword", Desc().at(0, 1, 0).hitbox(blade()));
  steps.step(3, []() {});
  steps.step(1, [sword]() mutable {
    CHECK(sword.hasHitbox());
    CHECK(sword.sweep(true).empty()); // the first frame of a swing: the pose it starts from
    sword.setRotation(glm::vec3(0.0f, 120.0f, 0.0f));
  });
  steps.step(1, [sword, post]() mutable {
    const std::vector<SweepHit> hits = sword.sweep(true);
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty()) {
      CHECK(hits[0].entity == post);
      CHECK(hits[0].distance >= 0.0f);
      CHECK_NEAR(hits[0].point.z, -0.5f, 0.2f);
    }
    sword.sweep(false);
    sword.setRotation(glm::vec3(0.0f));
  });
  // The control: the same two poses with no memory of the first (a static check at each end) find nothing
  steps.step(1, [sword]() mutable { CHECK(sword.sweep(true).empty()); });
  steps.step(1, [sword]() mutable {
    sword.setRotation(glm::vec3(0.0f, 120.0f, 0.0f));
    sword.resetHitbox();
    CHECK(sword.sweep(true).empty());
  });
}

TEST_CASE(hitbox_a_fast_slide_does_not_tunnel_through_a_thin_wall) {
  GameEntity wallBetween = wall(engine, "Thin Wall", glm::vec3(5.0f, 1.0f, 0.0f), glm::vec3(0.05f, 3.0f, 3.0f));
  GameEntity sword = engine.create("Sword", Desc().at(0, 1, 0).hitbox(blade()));
  steps.step(3, []() {});
  steps.step(1, [sword]() mutable { CHECK(sword.sweep(true).empty()); });
  steps.step(1, [sword, wallBetween]() mutable {
    sword.setPosition(glm::vec3(12.0f, 1.0f, 0.0f)); // 12 units in a frame: well past the wall
    const std::vector<SweepHit> hits = sword.sweep(true);
    CHECK_EQ(hits.size(), size_t(1));
    CHECK(has(hits, wallBetween));
  });
}

TEST_CASE(hitbox_hits_each_target_once_per_swing_and_again_on_the_next) {
  GameEntity a = wall(engine, "A", glm::vec3(0.5f, 1.0f, 0.0f));
  GameEntity b = wall(engine, "B", glm::vec3(0.8f, 1.0f, 0.0f));
  GameEntity sword = engine.create("Sword", Desc().at(0, 1, 0).hitbox(blade()));
  steps.step(3, []() {});
  steps.step(1, [sword, a, b]() mutable {
    const std::vector<SweepHit> first = sword.sweep(true);
    CHECK_EQ(first.size(), size_t(2));
    CHECK(has(first, a) && has(first, b));
    CHECK(sword.sweep(true).empty()); // still inside them: not again in the same swing
  });
  steps.step(1, [sword]() mutable { CHECK(sword.sweep(true).empty()); });
  steps.step(1, [sword, a, b]() mutable {
    CHECK(sword.sweep(false).empty());                    // the swing ends...
    const std::vector<SweepHit> next = sword.sweep(true); // ...and the next one hits both again
    CHECK_EQ(next.size(), size_t(2));
    CHECK(has(next, a) && has(next, b));
  });
  steps.step(1, [sword, a]() mutable {
    sword.resetHitbox(); // the same as ending it
    CHECK(has(sword.sweep(true), a));
  });
}

TEST_CASE(hitbox_ignores_its_own_hierarchy_and_the_wielder) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static)); // it stands, not falls
  GameEntity wielder = engine.create("Wielder", Desc().at(0, 0.9f, 0).character());
  GameEntity shield = engine.create("Shield", Desc("box").at(0.75f, 0.9f, 0.0f).size(0.2f).body(BodyType::Static));
  shield.setParent(wielder);
  GameEntity arm = engine.create("Arm", Desc());
  arm.setParent(wielder);
  GameEntity sword = engine.create("Sword", Desc().at(0, 0.9f, 0).hitbox(blade(0.2f)));
  sword.setParent(arm);
  GameEntity enemy = wall(engine, "Enemy", glm::vec3(1.1f, 0.9f, 0.0f));
  GameEntity bystander = wall(engine, "Bystander", glm::vec3(0.5f, 0.9f, 0.0f));
  HitboxOptions options = blade(0.2f);
  options.ignore = bystander.id();
  sword.setHitbox(options);
  steps.step(4, []() {});
  steps.step(1, [sword, wielder, shield, enemy, bystander]() mutable {
    const std::vector<SweepHit> hits = sword.sweep(true);
    CHECK_EQ(hits.size(), size_t(1)); // the wielder's capsule, its shield and the sword's own parent are not struck
    CHECK(has(hits, enemy));
    CHECK(!has(hits, wielder) && !has(hits, shield) && !has(hits, bystander));
  });
}

TEST_CASE(hitbox_layers_and_characters_filter_what_it_hits) {
  GameEntity foe = wall(engine, "Foe", glm::vec3(0.5f, 1.0f, 0.0f));
  foe.setLayer("enemy");
  GameEntity crate = wall(engine, "Crate", glm::vec3(0.8f, 1.0f, 0.0f));
  GameEntity guard = engine.create("Guard", Desc().at(0.65f, 0.9f, 0.5f).character());
  guard.setLayer("enemy");
  HitboxOptions onlyEnemies = blade(0.3f);
  onlyEnemies.layers = {"enemy"};
  GameEntity sword = engine.create("Sword", Desc().at(0, 1, 0).hitbox(onlyEnemies));
  steps.step(4, []() {});
  steps.step(1, [sword, foe, crate, guard, onlyEnemies]() mutable {
    const std::vector<SweepHit> hits = sword.sweep(true);
    CHECK(has(hits, foe) && has(hits, guard)); // on the "enemy" layer, a body and a character
    CHECK(!has(hits, crate));                  // on "default"
    sword.sweep(false);
    HitboxOptions noCharacters = onlyEnemies;
    noCharacters.characters = false;
    sword.setHitbox(noCharacters);
    const std::vector<SweepHit> bodiesOnly = sword.sweep(true);
    CHECK(has(bodiesOnly, foe));
    CHECK(!has(bodiesOnly, guard));
    sword.sweep(false);
    HitboxOptions everything = blade(0.3f);
    sword.setHitbox(everything);
    const std::vector<SweepHit> all = sword.sweep(true);
    CHECK(has(all, foe) && has(all, crate) && has(all, guard));
  });
}

TEST_CASE(hitbox_ragdoll_bodies_report_the_entity_they_belong_to) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  GameEntity body = engine.create("Fallen", Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create("Fallen Model", Desc("models/knight/knight.glb").at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  GameEntity sword = engine.create("Sword", Desc().at(0, 0.5f, 0).hitbox(blade(0.2f)));
  steps.step(5, [model]() mutable { CHECK(model.ragdoll(true)); });
  steps.seconds(2.0f, []() {});
  steps.step(1, [sword, body, model]() mutable {
    // The blade lies across the hips of the knight on the floor (the character went where they are). The ragdoll's own
    // bodies belong to no entity: what is struck is the knight (the model, or the capsule it hangs under)
    const glm::vec3 hips(body.position().x - 0.3f, 0.12f, body.position().z);
    sword.setPosition(hips);
    const std::vector<SweepHit> hits = sword.sweep(true);
    bool owner = false;
    for (const SweepHit &hit : hits) {
      CHECK(hit.entity.valid());
      CHECK(hit.entity.name() == "Fallen" || hit.entity.name() == "Fallen Model" || hit.entity.name() == "Floor");
      owner = owner || hit.entity == body || hit.entity == model;
    }
    CHECK(owner);
  });
}

TEST_CASE(hitbox_fits_the_model_and_sets_its_own_defaults) {
  GameEntity pole = engine.create("Pole", Desc("models/tentacle/tentacle.glb").hitbox());
  steps.step(0, []() {});
  const Hitbox &fitted = engine.get<Hitbox>(pole.id());
  // The tentacle is long on Y: the capsule runs up it, from near the bottom to near the top
  CHECK(fitted.tip.y > fitted.start.y + 1.0f);
  CHECK_NEAR(fitted.start.x, fitted.tip.x, 1e-4f);
  CHECK(fitted.radius > 0.05f);

  GameEntity plain = engine.create("Plain", Desc());
  plain.setHitbox();
  CHECK(plain.hasHitbox());
  CHECK_NEAR(engine.get<Hitbox>(plain.id()).tip, glm::vec3(0.0f, 1.0f, 0.0f), 1e-6f);
  plain.removeHitbox();
  CHECK(!plain.hasHitbox());
  CHECK(plain.sweep(true).empty()); // no hitbox, no hits
  CHECK(pole.has("Hitbox"));
  CHECK(!plain.has("Hitbox"));
}

TEST_CASE(hitbox_is_saved_and_loaded_with_the_scene) {
  const std::string file = testing::tempDir("hitbox_scene") + "/scene.json";
  HitboxOptions options;
  options.start = glm::vec3(0.0f, 0.1f, 0.0f);
  options.tip = glm::vec3(0.0f, 1.2f, 0.1f);
  options.radius = 0.17f;
  options.characters = false;
  options.layers = {"enemy", "default"};
  GameEntity sword = engine.create("Sword", Desc().hitbox(options));
  CHECK(testing::saveWholeScene(engine, file));
  const std::string text = readFile(file);
  CHECK(text.find("\"Hitbox\"") != std::string::npos);
  CHECK(text.find("\"struck\"") == std::string::npos); // the state of a swing is not saved
  sword.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(2, [&engine]() {
    GameEntity loaded = engine.find("Sword");
    CHECK(loaded.valid());
    if (!loaded.valid())
      return;
    const Hitbox &hitbox = engine.get<Hitbox>(loaded.id());
    CHECK_NEAR(hitbox.start, glm::vec3(0.0f, 0.1f, 0.0f), 1e-5f);
    CHECK_NEAR(hitbox.tip, glm::vec3(0.0f, 1.2f, 0.1f), 1e-5f);
    CHECK_NEAR(hitbox.radius, 0.17f, 1e-5f);
    CHECK(!hitbox.characters);
    CHECK_EQ(hitbox.layers.size(), size_t(2));
    CHECK(!hitbox.active && hitbox.struck.empty());
  });
}

TEST_CASE(hitbox_on_a_bone_sweeps_with_the_hand) {
  // The knight's sword hand swings through the clip: a post placed at where the blade will be is struck, and the
  // wielder never is. The hitbox hangs from handslot.r like the example's sword.
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  GameEntity body = engine.create("Knight", Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create("Knight Model", Desc("models/knight/knight.glb").at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator("games/knight/animators/knight.json");
  HitboxOptions options;
  options.start = glm::vec3(0.0f, 0.43f, 0.0f);
  options.tip = glm::vec3(0.0f, 1.4f, 0.0f);
  options.radius = 0.3f;
  GameEntity sword = engine.create("Sword", Desc().hitbox(options));
  CHECK(sword.attachTo(model, "handslot.r"));
  // A wide wall of posts in front of the knight (it faces +Z here): the swing cannot miss all of them
  std::vector<GameEntity> posts;
  for (int i = -4; i <= 4; ++i)
    posts.push_back(
        wall(engine, "Post " + std::to_string(i), glm::vec3(0.25f * i, 1.0f, 0.55f), glm::vec3(0.1f, 2.0f, 0.1f)));
  auto struck = std::make_shared<std::vector<Entity>>();
  auto repeated = std::make_shared<bool>(false);
  steps.step(10, []() {});
  steps.step(1, [model]() mutable {
    model.setParam("grounded", true); // what the example's script tells the machine
    model.trigger("attack");
  });
  everyFrame(steps, 120, [model, sword, body, struck, repeated]() mutable {
    for (const SweepHit &hit : sword.sweep(model.inAnimationWindow("damage"))) {
      CHECK(hit.entity != body && hit.entity != model && hit.entity != sword);
      if (std::find(struck->begin(), struck->end(), hit.entity.id()) != struck->end())
        *repeated = true;
      struck->push_back(hit.entity.id());
    }
  });
  steps.step(1, [struck, repeated]() {
    CHECK(!struck->empty()); // the swing reached something
    CHECK(!*repeated);       // and nothing twice in one swing
  });
}

namespace {
// How many pixels of a screenshot have the debug view's cyan (the capsule's outline; nothing else on screen is)
// Vertices in what ImGui drew last frame (windows, and the background list the debug views draw into)
int drawnVertices() {
  const ImDrawData *data = ImGui::GetDrawData();
  return data ? data->TotalVtxCount : 0;
}

int cyanPixels(const std::string &bmpPath) {
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return -1;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  int count = 0;
  if (rgba) {
    for (int y = 0; y < rgba->h; ++y) {
      const uint8_t *row = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch;
      for (int x = 0; x < rgba->w; ++x)
        if (row[x * 4 + 2] > 120 && row[x * 4 + 1] > 90 && row[x * 4] < 110 && row[x * 4 + 2] > row[x * 4 + 1] + 20)
          ++count;
    }
    SDL_DestroySurface(rgba);
  }
  return count;
}
} // namespace

TEST_CASE(hitbox_debug_view_draws_the_capsule_only_when_asked) {
  const std::string dir = testing::tempDir("hitbox_view");
  engine.create("Blade", Desc().at(0, 2, 0).hitbox([] {
    HitboxOptions options = blade(0.3f);
    options.start = glm::vec3(-1.5f, 0.0f, 0.0f);
    options.tip = glm::vec3(1.5f, 0.0f, 0.0f);
    return options;
  }()));
  auto off = std::make_shared<int>(0), on = std::make_shared<int>(0);
  steps.step(0, [&engine]() {
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.getSystemManager().getSystem<EditorUISystem>().setMaximized(true); // only the game view and the toolbar
  });
  auto offVertices = std::make_shared<int>(0);
  steps.step(6, [&engine, dir, offVertices]() {
    *offVertices = drawnVertices();
    engine.captureScreenshot(dir + "/off.bmp", 0.0f, false);
  });
  steps.step(3, [&engine, dir, off]() {
    *off = cyanPixels(dir + "/off.bmp");
    CHECK(!engine.getSystemManager().getSystem<EditorUISystem>().showHitboxes());
    engine.getSystemManager().getSystem<EditorUISystem>().setShowHitboxes(true);
  });
  steps.step(3, [&engine, dir, offVertices]() {
    // The capsule's rings and sides: many more vertices in what ImGui draws, whatever the driver makes of them
    CHECK(drawnVertices() > *offVertices + 100); // ~150 for this capsule
    engine.captureScreenshot(dir + "/on.bmp", 0.0f, false);
  });
  steps.step(3, [dir, off, on]() {
    *on = cyanPixels(dir + "/on.bmp");
    // On macOS the lines show in the screenshot; software OpenGL (Linux, Windows CI) composes the view differently, so
    // the pixels are only reported. What must hold everywhere is that the view hands ImGui its lines (below).
    if (*on <= *off + 150)
      printf("hitbox view: %d cyan pixels on, %d off (not counted on this driver)\n", *on, *off);
  });
}

namespace {
// How much of a model's body (at rest) a set of capsules holds: the share of its points inside one of them, the points
// of the body (skin and the rigid pieces on a bone) and those of what it holds (pieces hung from other nodes) apart
struct Coverage {
  float body = 0.0f, held = 0.0f;
};
float segmentDistance(const glm::vec3 &p, const glm::vec3 &a, const glm::vec3 &b) {
  const glm::vec3 ab = b - a;
  const float t = glm::dot(ab, ab) > 1e-12f ? glm::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f) : 0.0f;
  return glm::length(p - (a + ab * t));
}
Coverage coverageOf(const MeshAnimation &animation, const RagdollDescription &description, bool hurt) {
  const Skeleton &skeleton = animation.skeleton;
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
  struct Shape {
    glm::vec3 a, b;
    float radius;
  };
  std::vector<Shape> shapes;
  for (const RagdollBoneDescription &bone : description.bones) {
    glm::mat3 basis(globals[bone.node]);
    for (int c = 0; c < 3; ++c)
      basis[c] = glm::normalize(basis[c]);
    const glm::vec3 origin = glm::vec3(globals[bone.node][3]) + (hurt ? basis * bone.hurtOffset : glm::vec3(0.0f));
    const glm::vec3 along = glm::normalize(basis * bone.direction);
    if (hurt)
      shapes.push_back({origin + along * bone.hurtStart, origin + along * bone.hurtEnd, bone.hurtRadius});
    else
      shapes.push_back({origin + along * bone.radius, origin + along * (bone.length - bone.radius), bone.radius});
  }
  std::vector<bool> isBone(skeleton.nodes.size(), false);
  for (const RagdollBoneDescription &bone : description.bones)
    isBone[static_cast<size_t>(bone.node)] = true;
  int body = 0, bodyIn = 0, held = 0, heldIn = 0;
  for (const BodyPoint &point : animation.bodyPoints) {
    // The engine's rule: a rigid piece is body when its node or the node it hangs from is a bone
    const int parent = skeleton.nodes[static_cast<size_t>(point.node)].parent;
    const bool isHeld = point.rigid && !isBone[static_cast<size_t>(point.node)] &&
                        !(parent >= 0 && isBone[static_cast<size_t>(parent)]);
    bool inside = false;
    for (const Shape &shape : shapes)
      inside = inside || segmentDistance(point.position, shape.a, shape.b) <= shape.radius;
    (isHeld ? held : body) += 1;
    (isHeld ? heldIn : bodyIn) += inside ? 1 : 0;
  }
  return {body ? float(bodyIn) / float(body) : 0.0f, held ? float(heldIn) / float(held) : 0.0f};
}
} // namespace

// The hurtboxes are fitted to the mesh around each bone (the ragdoll's capsules stay thin, for a limp body): the
// knight's body is held by them, its sword and shield are not, and the ragdoll file's hurtScale and hurtRadius change
// them
TEST_CASE(hitbox_hurtboxes_fit_the_body) {
  GameEntity model = engine.create("Knight Model", Desc("models/knight/knight.glb"));
  steps.step(2, [&engine, model]() {
    const Mesh &mesh =
        engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(model.id()).meshHandle);
    CHECK(mesh.getAnimation() != nullptr);
    if (!mesh.getAnimation())
      return;
    const MeshAnimation &animation = *mesh.getAnimation();
    CHECK(animation.bodyPoints.size() > 3000);
    const RagdollDescription fitted =
        describeRagdoll(animation.skeleton, mesh.getBoundsMin(), mesh.getBoundsMax(), nullptr, &animation.bodyPoints);
    CHECK(fitted.valid());
    const Coverage ragdoll = coverageOf(animation, fitted, false), hurt = coverageOf(animation, fitted, true);
    std::printf("knight body held: ragdoll %.2f, hurtboxes %.2f; held items: ragdoll %.2f, hurtboxes %.2f\n",
                ragdoll.body, hurt.body, ragdoll.held, hurt.held);
    // The ragdoll's thin capsules hold next to none of the chunky knight; the hurtboxes hold most of it (round caps
    // leave the corners of a boxy mesh out) and little of the sword and shield, which are only near the forearms
    CHECK(ragdoll.body < 0.1f);
    CHECK(hurt.body > 0.75f);
    CHECK(hurt.held < 0.35f);
    for (const RagdollBoneDescription &bone : fitted.bones) {
      CHECK(bone.hurtFitted);
      CHECK(bone.hurtRadius > bone.radius); // never thinner than the ragdoll's, on this model
      CHECK(bone.hurtStart <= bone.hurtEnd);
    }

    // The ragdoll file: a scale for all, a scale or a radius for one bone; the ragdoll capsules stay as they were
    const nlohmann::json overrides = nlohmann::json::parse(
        R"({"hurtScale": 2, "bones": {"head": {"hurtRadius": 0.1}, "spine": {"hurtScale": 1.5}}})");
    const RagdollDescription changed = describeRagdoll(animation.skeleton, mesh.getBoundsMin(), mesh.getBoundsMax(),
                                                       &overrides, &animation.bodyPoints);
    CHECK_EQ(changed.bones.size(), fitted.bones.size());
    for (size_t i = 0; i < changed.bones.size() && i < fitted.bones.size(); ++i) {
      const RagdollBoneDescription &now = changed.bones[i], &before = fitted.bones[i];
      CHECK_NEAR(now.radius, before.radius, 1e-6f);
      const float expected = now.name == "head"    ? 0.1f * 2.0f
                             : now.name == "spine" ? before.hurtRadius * 3.0f
                                                   : before.hurtRadius * 2.0f;
      CHECK_NEAR(now.hurtRadius, expected, 1e-5f);
    }

    // Without the body points (or a bone with too few): the ragdoll capsule
    const RagdollDescription plain =
        describeRagdoll(animation.skeleton, mesh.getBoundsMin(), mesh.getBoundsMax(), nullptr, nullptr);
    for (const RagdollBoneDescription &bone : plain.bones) {
      CHECK(!bone.hurtFitted);
      CHECK_NEAR(bone.hurtRadius, bone.radius, 1e-6f);
      CHECK_NEAR(bone.hurtStart, bone.radius, 1e-6f);
      CHECK_NEAR(bone.hurtEnd, bone.length - bone.radius, 1e-6f);
    }
  });
}

// The fit's edges, with body points made by hand on the knight's skeleton: a bone with fewer than 8 points keeps its
// ragdoll capsule, a thick short cluster makes a ball, rigid pieces count on a bone or hung right on one but not
// further down (a sword in a hand slot), and hurt keys of the wrong type are ignored instead of refusing the ragdoll
TEST_CASE(hitbox_hurtboxes_fit_edge_cases) {
  GameEntity model = engine.create("Knight Model", Desc("models/knight/knight.glb"));
  steps.step(2, [&engine, model]() {
    const Mesh &mesh =
        engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(model.id()).meshHandle);
    if (!mesh.getAnimation()) {
      CHECK(mesh.getAnimation() != nullptr);
      return;
    }
    const Skeleton &skeleton = mesh.getAnimation()->skeleton;
    const auto nodeNamed = [&skeleton](const std::string &name) {
      for (size_t i = 0; i < skeleton.nodes.size(); ++i)
        if (skeleton.nodes[i].name == name)
          return static_cast<int>(i);
      return -1;
    };
    const int head = nodeNamed("head"), helmet = nodeNamed("Knight_Helmet"), sword = nodeNamed("1H_Sword");
    CHECK(head >= 0 && helmet >= 0 && sword >= 0);
    if (head < 0 || helmet < 0 || sword < 0)
      return;
    std::vector<glm::mat4> globals, joints;
    SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
    const glm::vec3 headAt(globals[static_cast<size_t>(head)][3]);
    const auto describe = [&](const std::vector<BodyPoint> &points, const nlohmann::json *overrides = nullptr) {
      return describeRagdoll(skeleton, mesh.getBoundsMin(), mesh.getBoundsMax(), overrides, &points);
    };
    const auto headOf = [](const RagdollDescription &description) -> const RagdollBoneDescription * {
      for (const RagdollBoneDescription &bone : description.bones)
        if (bone.name == "head")
          return &bone;
      return nullptr;
    };
    // A ring of points around the head, `count` of them, `node`/`rigid` as given
    const auto ring = [&](int count, int node, bool rigid, float radius = 0.2f) {
      std::vector<BodyPoint> points;
      for (int i = 0; i < count; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(count);
        points.push_back({headAt + glm::vec3(radius * std::cos(angle), 0.1f, radius * std::sin(angle)), node, rigid});
      }
      return points;
    };

    // 7 points: too few, the ragdoll capsule; 8: fitted, and a ring this flat is a ball as thick as the ring
    RagdollDescription seven = describe(ring(7, head, false));
    RagdollDescription eight = describe(ring(8, head, false));
    if (const RagdollBoneDescription *bone = headOf(seven)) {
      CHECK(!bone->hurtFitted);
      CHECK_NEAR(bone->hurtRadius, bone->radius, 1e-6f);
    }
    if (const RagdollBoneDescription *bone = headOf(eight)) {
      CHECK(bone->hurtFitted);
      CHECK_NEAR(bone->hurtStart, bone->hurtEnd, 1e-6f);
      CHECK_NEAR(bone->hurtRadius, 0.2f, 0.03f);
    }
    // Rigid: on the head itself and hung right on it (the helmet) count for the head; a sword below a hand slot
    // counts for nothing
    CHECK(headOf(describe(ring(8, head, true))) && headOf(describe(ring(8, head, true)))->hurtFitted);
    CHECK(headOf(describe(ring(8, helmet, true))) && headOf(describe(ring(8, helmet, true)))->hurtFitted);
    const RagdollDescription swordOnly = describe(ring(8, sword, true));
    for (const RagdollBoneDescription &bone : swordOnly.bones)
      CHECK(!bone.hurtFitted);

    // Wrong types are ignored (the ragdoll is still described); zero or negative scales are clamped, not inverted
    const nlohmann::json wrong =
        nlohmann::json::parse(R"({"hurtScale": "big", "bones": {"head": {"hurtRadius": null, "hurtScale": -3}}})");
    const RagdollDescription typed = describe(ring(8, head, false), &wrong);
    CHECK(typed.valid());
    if (const RagdollBoneDescription *bone = headOf(typed)) {
      CHECK(bone->hurtRadius > 0.0f);
      CHECK(bone->hurtRadius < 0.01f); // -3 clamps to the smallest scale (0.01)
    }
    // A radius given to a bone with no fit: around the ragdoll capsule's ends
    const nlohmann::json given = nlohmann::json::parse(R"({"bones": {"head": {"hurtRadius": 0.3}}})");
    const RagdollDescription unfitted = describe({}, &given);
    if (const RagdollBoneDescription *bone = headOf(unfitted)) {
      CHECK(!bone->hurtFitted);
      CHECK_NEAR(bone->hurtRadius, 0.3f, 1e-6f);
      CHECK(bone->hurtStart <= bone->hurtEnd);
    }
  });
}

// Hurtboxes (RagdollSettings::hurtboxes): a standing character is hit on its bones' capsules, as the animation poses
// them, with the bone said; a blade inside its character capsule that touches no limb misses, as it would not without
// them
TEST_CASE(hitbox_hurtboxes_hit_the_bones_and_say_which) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  GameEntity body = engine.create("Knight", Desc().at(0, 0.95f, 0).character());
  GameEntity model = engine.create("Knight Model", Desc("models/knight/knight.glb").at(0, 0.05f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator("../tests/fixtures/animators/footik_none.json");
  GameEntity plain = engine.create("Plain", Desc().at(5, 0.95f, 0).character());
  GameEntity sword = engine.create("Sword", Desc().at(-10, 0, 0).hitbox(blade(0.05f)));
  steps.step(10, [&engine, body, plain, sword]() mutable {
    RagdollSettings settings;
    settings.hurtboxes = true;
    engine.setRagdollSettings(body.id(), settings);
    auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
    CHECK(ragdolls.usesHurtboxes(body.id()));
    CHECK(!ragdolls.usesHurtboxes(plain.id()));
    std::vector<RagdollSystem::HurtCapsule> capsules;
    CHECK(ragdolls.hurtCapsules(body.id(), capsules));
    CHECK(capsules.size() >= 10);
    // The highest capsule is the head's: a blade across its middle hits it, and says so
    const RagdollSystem::HurtCapsule *head = nullptr;
    for (const RagdollSystem::HurtCapsule &capsule : capsules)
      if (!head || capsule.b.y + capsule.a.y > head->b.y + head->a.y)
        head = &capsule;
    if (!head)
      return;
    // In the world: the fitted radius times the model's scale (0.8)
    const auto description = ragdolls.descriptionOf(engine.get<Model>(engine.find("Knight Model").id()).meshHandle, "");
    for (const RagdollBoneDescription &bone : description->bones)
      if (bone.name == head->bone)
        CHECK_NEAR(head->radius, bone.hurtRadius * 0.8f, 1e-4f);
    const glm::vec3 middle = (head->a + head->b) * 0.5f;
    sword.setPosition(middle - glm::vec3(0.5f, 0.0f, 0.0f)); // the blade runs 1 along +X: through the middle
    std::vector<SweepHit> hits = sword.sweep(true);
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty()) {
      CHECK(hits[0].entity == body);
      CHECK_EQ(hits[0].bone, head->bone);
    }
    sword.sweep(false);

    // A spot inside the character capsule (radius 0.35, x = z = 0) that no hurtbox reaches: missed there. The fitted
    // hurtboxes fill most of the chunky knight's capsule, so the spot is looked for rather than written down.
    HitboxOptions point;
    point.start = glm::vec3(0.0f);
    point.tip = glm::vec3(0.01f, 0.0f, 0.0f);
    point.radius = 0.02f;
    GameEntity needle = engine.create("Needle", Desc().at(-10, 0, 0).hitbox(point));
    std::optional<glm::vec3> clear;
    for (float y = 0.45f; y <= 1.45f && !clear; y += 0.05f)
      for (float angle = 0.0f; angle < 6.28f && !clear; angle += 0.2f)
        for (float r = 0.3f; r >= 0.05f && !clear; r -= 0.05f) {
          const glm::vec3 spot(r * std::cos(angle), y, r * std::sin(angle));
          bool free = true;
          for (const RagdollSystem::HurtCapsule &capsule : capsules) {
            const glm::vec3 ab = capsule.b - capsule.a;
            const float t = glm::dot(ab, ab) > 1e-12f
                                ? glm::clamp(glm::dot(spot - capsule.a, ab) / glm::dot(ab, ab), 0.0f, 1.0f)
                                : 0.0f;
            free = free && glm::length(spot - (capsule.a + ab * t)) > capsule.radius + 0.06f;
          }
          if (free)
            clear = spot;
        }
    CHECK(clear.has_value());
    if (clear) {
      needle.setPosition(*clear);
      CHECK(needle.sweep(true).empty());
      needle.sweep(false);
      // The same spot on a character without hurtboxes is its capsule: hit, with no bone
      needle.setPosition(*clear + glm::vec3(5.0f, 0.0f, 0.0f));
      hits = needle.sweep(true);
      CHECK_EQ(hits.size(), size_t(1));
      if (!hits.empty()) {
        CHECK(hits[0].entity == plain);
        CHECK(hits[0].bone.empty());
      }
      needle.sweep(false);
    }

    // A swing that crosses the legs between two frames hits a leg, though both poses are clear of it
    sword.setPosition(glm::vec3(-0.5f, 0.5f, -0.6f));
    CHECK(sword.sweep(true).empty());
    sword.setPosition(glm::vec3(-0.5f, 0.5f, 0.6f));
    hits = sword.sweep(true);
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty())
      CHECK(!hits[0].bone.empty());
    sword.sweep(false);

    // A hitbox that leaves characters alone leaves their hurtboxes alone too
    HitboxOptions trap = blade(0.05f);
    trap.characters = false;
    GameEntity spikes = engine.create("Spikes", Desc().at(-10, 0, 0).hitbox(trap));
    spikes.setPosition(middle - glm::vec3(0.5f, 0.0f, 0.0f));
    CHECK(spikes.sweep(true).empty());
  });
}
