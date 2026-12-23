// Decals: cutting triangles against a box, sticking them on models and terrain (and not on what takes none), how they
// end, what they look like, following what they are on, and the Decal component.

#include "components/componentJson.h"
#include "components/decal.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/material.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/decals.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <memory>

namespace {
Decals &decalsOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>().decals(); }

DecalOptions at(const glm::vec3 &position, const glm::vec3 &normal = glm::vec3(0, 1, 0), float size = 1.0f) {
  DecalOptions options;
  options.position = position;
  options.normal = normal;
  options.size = glm::vec2(size);
  return options;
}

// A thing of the scene's, as the editor makes: the game's own are not static
GameEntity sceneBox(Engine &engine, const char *name, const Desc &desc) {
  engine.getEntityManager().setCreatingRuntime(false);
  GameEntity made = engine.create(name, desc);
  engine.getEntityManager().setCreatingRuntime(true);
  return made;
}

float areaOf(const std::vector<DecalVertex> &vertices) {
  float area = 0.0f;
  for (size_t i = 0; i + 2 < vertices.size(); i += 3)
    area += 0.5f * glm::length(glm::cross(vertices[i + 1].position - vertices[i].position,
                                          vertices[i + 2].position - vertices[i].position));
  return area;
}

struct Seen {
  glm::vec3 color{0.0f}; // of the middle of the picture
  bool ok = false;
};

// Takes a picture and keeps the color in the middle
void see(Engine &engine, testing::Steps &steps, const std::string &name, const std::shared_ptr<Seen> &seen) {
  const std::string path = testing::tempDir("decal") + "/" + name + ".bmp";
  steps.step(3, [&engine, path] { engine.captureScreenshot(path, 0.0f, false); });
  steps.step(3, [path, seen] {
    SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
    SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    CHECK(rgba != nullptr);
    if (rgba) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2) * rgba->pitch + (rgba->w / 2) * 4;
      seen->color = glm::vec3(p[0], p[1], p[2]);
      seen->ok = true;
    }
    SDL_DestroySurface(rgba);
    SDL_DestroySurface(loaded);
  });
}

// A gray floor under a light, seen from above
void floorScene(Engine &engine) {
  engine.setWindowSize(320, 200);
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  sceneBox(engine, "Floor", Desc("box").at(0, -0.5f, 0).size(10, 1, 10).color(0.6f, 0.6f, 0.6f));
  engine.entities()
      .create("Sun")
      .withTransform(glm::vec3(0.0f))
      .withLight(Light::directional(glm::vec3(0, -1, 0)))
      .build();
  engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0, 4, 0.01f), glm::vec3(0.0f));
}
} // namespace

TEST_CASE(decal_cutter_keeps_what_is_in_the_box) {
  const glm::mat4 box = decals::boxAt(glm::vec3(0.0f), glm::vec3(0, 1, 0), 0.0f, glm::vec2(2.0f, 1.0f), 0.5f);
  const decals::Cutter cutter(box, glm::mat4(1.0f), 60.0f);
  CHECK(cutter.valid());
  const glm::vec3 up(0, 1, 0);
  const decals::Cutter::Corner large[3] = {{{-50, 0, 50}, up}, {{50, 0, 50}, up}, {{0, 0, -50}, up}};
  std::vector<DecalVertex> cut;
  cutter.cut(large, false, cut);
  CHECK(!cut.empty());
  CHECK_NEAR(areaOf(cut), 2.0f, 1e-3f); // all of the box's 2 by 1, whatever its triangles
  for (const DecalVertex &vertex : cut) {
    CHECK(std::abs(vertex.position.x) <= 1.0001f && std::abs(vertex.position.z) <= 0.5001f);
    // The picture's right is +X and its top -Z
    CHECK_NEAR(vertex.uv.x, vertex.position.x / 2.0f + 0.5f, 1e-4f);
    CHECK_NEAR(vertex.uv.y, 0.5f - vertex.position.z, 1e-4f);
    // Still the way it was: counterclockwise from above
    CHECK_NEAR(vertex.normal.y, 1.0f, 1e-4f);
  }
  for (size_t i = 0; i + 2 < cut.size(); i += 3)
    CHECK(glm::cross(cut[i + 1].position - cut[i].position, cut[i + 2].position - cut[i].position).y >= 0.0f);

  // Too high, seen from below, and too steep
  std::vector<DecalVertex> none;
  const decals::Cutter::Corner high[3] = {{{-5, 1, 5}, up}, {{5, 1, 5}, up}, {{0, 1, -5}, up}};
  cutter.cut(high, false, none);
  const decals::Cutter::Corner below[3] = {{{-5, 0, 5}, -up}, {{0, 0, -5}, -up}, {{5, 0, 5}, -up}};
  cutter.cut(below, false, none);
  const glm::vec3 side(1, 0, 0);
  const decals::Cutter::Corner wall[3] = {{{0, -5, 5}, side}, {{0, -5, -5}, side}, {{0, 5, 0}, side}};
  cutter.cut(wall, false, none);
  CHECK(none.empty());
  cutter.cut(below, true, none); // seen from both sides
  CHECK(!none.empty());

  CHECK(cutter.reaches(glm::vec3(-9.0f), glm::vec3(9.0f)));
  CHECK(!cutter.reaches(glm::vec3(3.0f, -1.0f, -1.0f), glm::vec3(5.0f, 1.0f, 1.0f)));

  // Boxes and models with no volume, or that are not numbers
  CHECK(!decals::Cutter(glm::mat4(0.0f), glm::mat4(1.0f), 60.0f).valid());
  CHECK(!decals::Cutter(box, glm::scale(glm::mat4(1.0f), glm::vec3(1, 0, 1)), 60.0f).valid());
  CHECK(!decals::Cutter(glm::mat4(std::nanf("")), glm::mat4(1.0f), 60.0f).valid());
}

TEST_CASE(decal_box_stands_up_on_walls) {
  // On a wall that faces +Z the picture's right is +X and its top is up
  const glm::mat4 wall = decals::boxAt(glm::vec3(1, 2, 3), glm::vec3(0, 0, 1), 0.0f, glm::vec2(2, 3), 0.5f);
  CHECK_NEAR(glm::vec3(wall[0]), glm::vec3(2, 0, 0), 1e-5f);
  CHECK_NEAR(glm::vec3(wall[1]), glm::vec3(0, 0, 0.5f), 1e-5f);
  CHECK_NEAR(glm::vec3(wall[2]), glm::vec3(0, -3, 0), 1e-5f);
  CHECK_NEAR(glm::vec3(wall[3]), glm::vec3(1, 2, 3), 1e-5f);
  for (const glm::vec3 &normal : {glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::vec3(1, 1, 0), glm::vec3(0.0f)})
    CHECK_NEAR(glm::determinant(glm::mat3(decals::boxAt({}, normal, 37.0f, glm::vec2(1.0f), 1.0f))), 1.0f, 1e-4f);
}

TEST_CASE(decals_go_on_surfaces_and_not_in_the_air) {
  floorScene(engine);
  engine.create("Ball", Desc("sphere").at(3, 1, 0));
  engine.create("Ghost", Desc("box").at(-3, 1, 0));
  engine.get<Model>(engine.find("Ghost").id()).opacity = 0.5f;
  engine.create("Gone", Desc("box").at(-3, 1, 3));
  engine.getComponentManager().addInPlace<Hidden>(engine.find("Gone").id());
  CHECK(engine.addDecal(at(glm::vec3(0.0f))) != 0);
  CHECK(engine.addDecal(at(glm::vec3(3, 2, 0))) != 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(0, 5, 0))), 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(-3, 1.5f, 0))), 0);                    // see-through
  CHECK_EQ(engine.addDecal(at(glm::vec3(-3, 1.5f, 3))), 0);                    // hidden
  CHECK_EQ(engine.addDecal(at(glm::vec3(0.0f), glm::vec3(0, -1, 0))), 0);      // from inside the floor
  CHECK_EQ(engine.addDecal(at(glm::vec3(0.0f), glm::vec3(0, 1, 0), 0.0f)), 0); // of no size
  CHECK_EQ(engine.addDecal(at(glm::vec3(std::nanf("")))), 0);
  CHECK_EQ(engine.decalCount(), 2);

  // Over the edge of a box onto what is below it, or only on the one that was asked for
  const GameEntity low = engine.create("Low", Desc("box").at(0, 0.1f, 3).size(1, 0.2f, 1));
  DecalOptions edge = at(glm::vec3(0.5f, 0.1f, 3));
  edge.reach = 0.6f;
  CHECK(engine.addDecal(edge) != 0);
  steps.step(1, [&engine, edge, low] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(3)); // floor, ball, box
    engine.clearDecals();
    DecalOptions one = edge;
    one.entity = low.id();
    CHECK(engine.addDecal(one) != 0);
    one.entity = engine.find("Ball").id();
    CHECK_EQ(engine.addDecal(one), 0);
  });
  steps.step(1, [&engine, low] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    CHECK_EQ(decalsOf(engine).batches()[0].entity, low.id());
  });
}

// Where the bones put a decal's vertex: as the vertex shader skins it
glm::vec3 skinned(const DecalVertex &vertex, const std::vector<glm::mat4> &pose) {
  glm::mat4 sum(0.0f);
  for (int i = 0; i < 4; ++i)
    sum += pose[static_cast<size_t>(vertex.joints[i])] * vertex.weights[i];
  sum[3][3] = 1.0f;
  return glm::vec3(sum * glm::vec4(vertex.position, 1.0f));
}

TEST_CASE(decals_go_on_animated_models_and_bend_with_them) {
  floorScene(engine);
  GameEntity knight = engine.create("Knight", Desc("models/knight/knight.glb").at(0, 0, 0));
  knight.play("Walking_A");
  auto pose = std::make_shared<std::vector<glm::mat4>>();
  auto cut = std::make_shared<std::vector<glm::vec3>>();
  steps.step(10, [&engine, knight, pose] {
    DecalOptions options = at(glm::vec3(0, 1, 0), glm::vec3(0, 0, 1), 0.6f);
    options.reach = 2.0f;
    options.turn = 0.0f;
    options.entity = knight.id();
    CHECK(engine.addDecal(options) != 0);
    *pose = *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(knight.id());
  });
  steps.step(1, [&engine, knight, pose, cut] {
    const Decals &decals = decalsOf(engine);
    CHECK_EQ(decals.batches().size(), size_t(1));
    if (decals.batches().size() != 1)
      return;
    CHECK(decals.batches()[0].skinned);
    CHECK_EQ(decals.batches()[0].entity, knight.id());
    CHECK(decals.vertices().size() >= 30);
    // In the pose it was cut in, the bones put it back where it was cut: inside its box, on the front of the chest
    const glm::mat4 model = TransformSystem::calculateModelMatrix(engine.get<Transform>(knight.id()));
    int inside = 0;
    for (const DecalVertex &vertex : decals.vertices()) {
      CHECK_NEAR(vertex.weights.x + vertex.weights.y + vertex.weights.z + vertex.weights.w, 1.0f, 1e-4f);
      const glm::vec3 at = glm::vec3(model * glm::vec4(skinned(vertex, *pose), 1.0f));
      cut->push_back(at);
      inside += std::abs(at.x) <= 0.301f && std::abs(at.y - 1.0f) <= 0.301f && std::abs(at.z) <= 1.001f;
    }
    CHECK_EQ(inside, static_cast<int>(decals.vertices().size()));
  });
  // Walking, it goes along with the body
  steps.step(20, [&engine, knight, cut] {
    const Decals &decals = decalsOf(engine);
    const auto *now = engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(knight.id());
    CHECK(now != nullptr);
    if (!now || decals.vertices().size() != cut->size())
      return;
    float most = 0.0f;
    for (size_t v = 0; v < cut->size(); ++v)
      most = std::max(most, glm::length(skinned(decals.vertices()[v], *now) - (*cut)[v]));
    CHECK(most > 0.01f);
    CHECK(most < 0.5f);
  });
}

// Cut again for something else (a box under it went), the part on a walking body stays as it was cut
TEST_CASE(decal_on_an_animated_model_keeps_its_pose_when_cut_again) {
  floorScene(engine);
  GameEntity knight = engine.create("Knight", Desc("models/knight/knight.glb").at(0, 0, 0));
  knight.play("Walking_A");
  engine.create("Box", Desc("box").at(0, 1.0f, 0.9f).size(0.3f, 0.3f, 0.3f));
  auto before = std::make_shared<std::vector<glm::vec3>>();
  const auto onKnight = [knight](Engine &engine) {
    std::vector<glm::vec3> found;
    const Decals &decals = decalsOf(engine);
    for (const Decals::Batch &batch : decals.batches())
      if (batch.entity == knight.id())
        for (int v = batch.first; v < batch.first + batch.count; ++v)
          found.push_back(decals.vertices()[static_cast<size_t>(v)].position);
    return found;
  };
  steps.step(10, [&engine] {
    DecalOptions options = at(glm::vec3(0, 1, 0), glm::vec3(0, 0, 1), 1.0f);
    options.reach = 2.5f;
    options.turn = 0.0f;
    CHECK(engine.addDecal(options) != 0);
  });
  steps.step(1, [&engine, before, onKnight] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(2)); // the knight and the box
    *before = onKnight(engine);
    CHECK(!before->empty());
    engine.entity(engine.find("Box").id()).destroy();
  });
  steps.step(10, [&engine, before, onKnight] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    CHECK(onKnight(engine) == *before);
  });
}

TEST_CASE(decals_go_on_terrain) {
  const Entity ground = engine.editing().createTerrain("Ground", glm::vec3(5, 2, 5), 64.0f, 40.0f, 129);
  CHECK(engine.addDecal(at(glm::vec3(8, 2, 8), glm::vec3(0, 1, 0), 3.0f)) != 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(80, 2, 8))), 0); // past its side
  CHECK_EQ(engine.addDecal(at(glm::vec3(8, 9, 8))), 0);  // above it
  steps.step(1, [&engine, ground] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    CHECK_EQ(decalsOf(engine).batches()[0].entity, ground);
    CHECK(decalsOf(engine).triangleCount() > 40); // a square each half unit
    engine.find("Ground").destroy();
  });
  steps.step(2, [&engine] { CHECK_EQ(engine.decalCount(), 0); });
}

TEST_CASE(decals_bad_values_and_materials_that_change) {
  engine.editing().createTerrain("Ground", glm::vec3(0.0f), 512.0f, 40.0f, 1025);
  engine.create("Box", Desc("box").at(0, 20, 0).color(1, 1, 1));
  const float nan = std::nanf("");
  DecalOptions odd = at(glm::vec3(0, 20.5f, 0));
  odd.opacity = odd.roughness = odd.metallic = odd.maxAngle = odd.life = odd.fade = nan;
  odd.color = odd.normal = glm::vec3(nan);
  CHECK(engine.addDecal(odd) != 0);
  DecalOptions huge = at(glm::vec3(0.0f), glm::vec3(0, 1, 0), 1e6f);
  engine.addDecal(huge); // what matters is that it ends
  engine.removeDecal(engine.decalCount() > 1 ? 2 : 0);
  steps.step(2, [&engine] {
    for (const Decals::Batch &batch : decalsOf(engine).batches())
      CHECK(std::isfinite(batch.roughness) && std::isfinite(batch.metallic));
    CHECK_EQ(engine.decalCount(), 1);
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    resources.getMaterial(engine.get<Model>(engine.find("Box").id()).materialHandles.at(0))
        .setAlphaMode(AlphaMode::Mask);
  });
  steps.step(2, [&engine] { CHECK_EQ(engine.decalCount(), 0); });
}

TEST_CASE(decals_past_the_most_there_can_be_make_room) {
  floorScene(engine);
  CHECK_EQ(engine.graphics().maxDecals(), 256);
  engine.graphics().setMaxDecals(3);
  std::vector<int> ids;
  for (int i = 0; i < 5; ++i)
    ids.push_back(engine.addDecal(at(glm::vec3(i * 0.5f, 0, 0))));
  CHECK_EQ(engine.decalCount(), 3);
  CHECK(!engine.removeDecal(ids[1])); // gone already
  CHECK(engine.removeDecal(ids[4]));
  CHECK(!engine.removeDecal(ids[4]));
  CHECK_EQ(engine.decalCount(), 2);
  engine.graphics().setMaxDecals(1);
  CHECK_EQ(engine.decalCount(), 1);
  CHECK(engine.removeDecal(ids[3]));
  engine.graphics().setMaxDecals(0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(0.0f))), 0);
  engine.graphics().setMaxDecals(-5);
  CHECK_EQ(engine.graphics().maxDecals(), 0);
  engine.graphics().setMaxDecals(1 << 30);
  CHECK_EQ(engine.graphics().maxDecals(), 1024);
}

TEST_CASE(decals_end_in_time_and_with_what_they_are_on) {
  floorScene(engine);
  DecalOptions brief = at(glm::vec3(0.0f));
  brief.life = 0.5f;
  brief.fade = 9.0f; // no longer than it lives
  CHECK(engine.addDecal(brief) != 0);
  engine.create("Box", Desc("box").at(3, 0.5f, 0));
  CHECK(engine.addDecal(at(glm::vec3(3, 1, 0))) != 0);
  steps.step(20, [&engine] { CHECK_EQ(engine.decalCount(), 2); });
  steps.step(20, [&engine] {
    CHECK_EQ(engine.decalCount(), 1);
    engine.find("Box").destroy();
  });
  steps.step(2, [&engine] {
    CHECK_EQ(engine.decalCount(), 0);
    CHECK(decalsOf(engine).batches().empty());
  });
}

TEST_CASE(decals_show_and_follow_what_they_are_on) {
  floorScene(engine);
  auto plain = std::make_shared<Seen>(), red = std::make_shared<Seen>(), hidden = std::make_shared<Seen>(),
       moved = std::make_shared<Seen>(), dark = std::make_shared<Seen>();
  see(engine, steps, "plain", plain);
  steps.step(0, [&engine] {
    DecalOptions paint = at(glm::vec3(0.0f));
    paint.color = glm::vec3(1.0f, 0.05f, 0.05f);
    CHECK(engine.addDecal(paint) != 0);
  });
  see(engine, steps, "red", red);
  steps.step(0, [&engine, plain, red] {
    CHECK(std::abs(plain->color.r - plain->color.g) < 12.0f);
    CHECK(red->color.r > red->color.g * 2.0f);
    engine.getComponentManager().addInPlace<Hidden>(engine.find("Floor").id());
  });
  see(engine, steps, "hidden", hidden);
  steps.step(0, [&engine, hidden] {
    CHECK(hidden->color.r < hidden->color.g * 1.5f + 10.0f); // nothing floats there
    engine.getComponentManager().removeComponent<Hidden>(engine.find("Floor").id());
    engine.find("Floor").setPosition(glm::vec3(2, -0.5f, 0)); // the decal goes with it
  });
  see(engine, steps, "moved", moved);
  steps.step(0, [&engine, plain, moved] {
    CHECK_NEAR(moved->color.g, plain->color.g, 6.0f);
    engine.clearDecals();
    DecalOptions stain = at(glm::vec3(0.0f));
    stain.color = glm::vec3(0.5f);
    stain.blend = DecalBlend::Multiply;
    CHECK(engine.addDecal(stain) != 0);
  });
  see(engine, steps, "dark", dark);
  steps.step(0, [plain, dark] {
    CHECK(dark->color.g < plain->color.g * 0.85f);
    CHECK(dark->color.g > 3.0f);
    CHECK(std::abs(dark->color.r - dark->color.g) < 12.0f);
  });
}

// Of the floor's own color, over a floor whose light is all baked: it does not show. Stuck on before the bake, which
// gives the floor's mesh other vertices, and after it.
TEST_CASE(decals_take_the_lightmap_of_what_they_are_on) {
  floorScene(engine);
  engine.find("Sun").destroy();
  engine.get<Model>(engine.find("Floor").id()).staticMode = StaticMode::Yes;
  Light lamp = Light::point(glm::vec3(1.0f), 2.0f);
  lamp.range = 30.0f;
  lamp.mode = LightMode::Baked;
  engine.entities().create("Lamp").withTransform(glm::vec3(1.0f, 3.0f, 0.0f)).withLight(lamp).build();
  Lightmap &map = engine.getComponentManager().addInPlace<Lightmap>(sceneBox(engine, "Lightmap", Desc()).id());
  map.samples = 16;
  map.bakedPath = testing::tempDir("decal_lightmap") + "/room.lightmap";
  DecalOptions paint = at(glm::vec3(0.0f), glm::vec3(0, 1, 0), 2.0f);
  paint.color = glm::vec3(0.6f);
  paint.roughness = 0.5f;
  CHECK(engine.addDecal(paint) != 0);
  CHECK_EQ(engine.bakeLighting(), 1);
  auto before = std::make_shared<Seen>(), bare = std::make_shared<Seen>(), after = std::make_shared<Seen>();
  see(engine, steps, "before", before);
  steps.step(0, [&engine] {
    CHECK_EQ(engine.decalCount(), 1);
    engine.clearDecals();
  });
  see(engine, steps, "bare", bare);
  steps.step(0, [&engine, paint] { CHECK(engine.addDecal(paint) != 0); });
  see(engine, steps, "after", after);
  steps.step(0, [before, bare, after] {
    CHECK(bare->color.g > 40.0f);
    CHECK_NEAR(before->color, bare->color, 8.0f);
    CHECK_NEAR(after->color, bare->color, 8.0f);
    CHECK_NEAR(after->color, before->color, 2.0f);
  });
}

// What is in its box when it is placed, moving or not; while the game runs, what moves takes its part along
TEST_CASE(decal_component_paints_what_is_there) {
  floorScene(engine);
  const GameEntity crate =
      sceneBox(engine, "Crate", Desc("box").at(0, 0.1f, 0).size(0.5f, 0.2f, 0.5f).body(BodyType::Kinematic));
  const GameEntity stain = sceneBox(engine, "Stain", Desc().at(0, 0, 0));
  engine.getComponentManager().addInPlace<Decal>(stain.id());
  const Entity floor = engine.find("Floor").id();
  const auto on = [&engine](Entity entity) {
    int count = 0;
    for (const Decals::Batch &batch : decalsOf(engine).batches())
      count += batch.entity == entity;
    return count;
  };
  steps.step(2, [&engine, crate, floor, on] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(2));
    CHECK_EQ(on(floor), 1);
    CHECK_EQ(on(crate.id()), 1);
    CHECK_EQ(engine.decalCount(), 0); // not one of the game's
    engine.clearDecals();
    engine.find("Crate").setPosition(glm::vec3(3, 0.1f, 0));
  });
  steps.step(4, [&engine, crate, stain, on] {
    CHECK_EQ(on(crate.id()), 1); // it went along
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(2));
    engine.get<Transform>(stain.id()).position = glm::vec3(0, 9, 0);
  });
  steps.step(2, [&engine, stain] {
    CHECK(decalsOf(engine).batches().empty()); // off in the air
    engine.get<Transform>(stain.id()).position = glm::vec3(4.8f, 0, 0);
  });
  steps.step(2, [&engine] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    // What is around it changes: the floor goes away, and comes back
    engine.find("Floor").setPosition(glm::vec3(50, 0, 0));
  });
  steps.step(4, [&engine] {
    CHECK(decalsOf(engine).batches().empty());
    engine.find("Floor").setPosition(glm::vec3(0, -0.5f, 0));
  });
  steps.step(4, [&engine, stain] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    engine.getComponentManager().addInPlace<Hidden>(stain.id());
  });
  steps.step(2, [&engine, stain] {
    CHECK(decalsOf(engine).batches().empty());
    engine.getComponentManager().removeComponent<Hidden>(stain.id());
  });
  steps.step(2, [&engine] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    engine.find("Stain").destroy();
  });
  steps.step(2, [&engine] { CHECK(decalsOf(engine).batches().empty()); });
}

TEST_CASE(decal_component_keeps_its_fields) {
  Decal decal;
  decal.texture = "textures/decals/soot.png";
  decal.normalMap = "n.png";
  decal.color = glm::vec3(0.1f, 0.2f, 0.3f);
  decal.opacity = 0.5f;
  decal.size = glm::vec2(2, 3);
  decal.depth = 0.25f;
  decal.maxAngle = 33.0f;
  decal.blend = DecalBlend::Multiply;
  decal.roughness = 0.4f;
  decal.metallic = 0.6f;
  CHECK(nlohmann::json(decal).get<Decal>() == decal);
  CHECK(nlohmann::json::object().get<Decal>() == Decal());
  engine.getComponentManager().addInPlace<Decal>(engine.create("Stain", Desc()).id());
  CHECK(engine.find("Stain").has("Decal"));

  engine.loadScene("../examples/assets/scenes/decals.json");
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the demo to load", 600);
  steps.step(8, [&engine] {
    CHECK(engine.find("Painter").id() != -1);
    CHECK(decalsOf(engine).batches().size() >= 6); // two of its four go over more than one thing
    CHECK(engine.addDecal(at(glm::vec3(0, 0, 4))) != 0);
    engine.loadScene("../examples/assets/scenes/decals.json");
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the demo to load again", 600);
  steps.step(1, [&engine] { CHECK_EQ(engine.decalCount(), 0); });
}

TEST_CASE(decals_go_on_stop) {
  floorScene(engine);
  sceneBox(engine, "Stain", Desc().at(2, 0, 0));
  engine.getComponentManager().addInPlace<Decal>(engine.find("Stain").id());
  engine.editing().play();
  steps.step(2, [&engine] {
    CHECK(engine.addDecal(at(glm::vec3(0.0f))) != 0);
    CHECK_EQ(engine.decalCount(), 1);
  });
  steps.step(2, [&engine] { engine.editing().stop(); });
  steps.step(4, [&engine] {
    CHECK_EQ(engine.decalCount(), 0);
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1)); // the scene's own stays
  });
}
