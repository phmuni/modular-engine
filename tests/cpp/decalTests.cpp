// Decals: cutting triangles against a box, sticking them on models and terrain (and not on what takes none), how they
// end, what they look like, following what they are on, and the Decal component.

#include "components/componentJson.h"
#include "components/decal.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "rendering/decals.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "rendering/resources/material.h"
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
  engine.setSsao(false);
  engine.setState(Toggle::Shadows, false);
  sceneBox(engine, "Floor", Desc("box").at(0, -0.5f, 0).size(10, 1, 10).color(0.6f, 0.6f, 0.6f));
  engine.entities().create("Sun").withTransform(glm::vec3(0.0f)).withLight(Light::directional(glm::vec3(0, -1, 0))).build();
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
  engine.create("Knight", Desc("models/knight/knight.glb").at(3, 0, 3));
  CHECK(engine.addDecal(at(glm::vec3(0.0f))) != 0);
  CHECK(engine.addDecal(at(glm::vec3(3, 2, 0))) != 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(0, 5, 0))), 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(-3, 1.5f, 0))), 0); // see-through
  CHECK_EQ(engine.addDecal(at(glm::vec3(-3, 1.5f, 3))), 0); // hidden
  CHECK_EQ(engine.addDecal(at(glm::vec3(3, 1, 3), glm::vec3(0, 0, 1))), 0); // animated
  CHECK_EQ(engine.addDecal(at(glm::vec3(0.0f), glm::vec3(0, -1, 0))), 0); // from inside the floor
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

TEST_CASE(decals_go_on_terrain) {
  const Entity ground = engine.createTerrain("Ground", glm::vec3(5, 2, 5), 64.0f, 40.0f, 129);
  CHECK(engine.addDecal(at(glm::vec3(8, 2, 8), glm::vec3(0, 1, 0), 3.0f)) != 0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(80, 2, 8))), 0);  // past its side
  CHECK_EQ(engine.addDecal(at(glm::vec3(8, 9, 8))), 0);   // above it
  steps.step(1, [&engine, ground] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    CHECK_EQ(decalsOf(engine).batches()[0].entity, ground);
    CHECK(decalsOf(engine).triangleCount() > 40); // a square each half unit
    engine.find("Ground").destroy();
  });
  steps.step(2, [&engine] { CHECK_EQ(engine.decalCount(), 0); });
}

TEST_CASE(decals_bad_values_and_materials_that_change) {
  engine.createTerrain("Ground", glm::vec3(0.0f), 512.0f, 40.0f, 1025);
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
    resources.getMaterial(engine.get<Model>(engine.find("Box").id()).materialHandles.at(0)).setAlphaMode(AlphaMode::Mask);
  });
  steps.step(2, [&engine] { CHECK_EQ(engine.decalCount(), 0); });
}

TEST_CASE(decals_past_the_most_there_can_be_make_room) {
  floorScene(engine);
  CHECK_EQ(engine.maxDecals(), 256);
  engine.setMaxDecals(3);
  std::vector<int> ids;
  for (int i = 0; i < 5; ++i)
    ids.push_back(engine.addDecal(at(glm::vec3(i * 0.5f, 0, 0))));
  CHECK_EQ(engine.decalCount(), 3);
  CHECK(!engine.removeDecal(ids[1])); // gone already
  CHECK(engine.removeDecal(ids[4]));
  CHECK(!engine.removeDecal(ids[4]));
  CHECK_EQ(engine.decalCount(), 2);
  engine.setMaxDecals(1);
  CHECK_EQ(engine.decalCount(), 1);
  CHECK(engine.removeDecal(ids[3]));
  engine.setMaxDecals(0);
  CHECK_EQ(engine.addDecal(at(glm::vec3(0.0f))), 0);
  engine.setMaxDecals(-5);
  CHECK_EQ(engine.maxDecals(), 0);
  engine.setMaxDecals(1 << 30);
  CHECK_EQ(engine.maxDecals(), 1024);
}

TEST_CASE(decals_end_in_time_and_with_what_they_are_on) {
  floorScene(engine);
  DecalOptions brief = at(glm::vec3(0.0f));
  brief.life = 0.5f;
  brief.fade = 9.0f; // no longer than it lives
  CHECK(engine.addDecal(brief) != 0);
  const GameEntity box = engine.create("Box", Desc("box").at(3, 0.5f, 0));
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

TEST_CASE(decal_component_paints_what_is_static) {
  floorScene(engine);
  sceneBox(engine, "Crate", Desc("box").at(0, 0.1f, 0).size(0.5f, 0.2f, 0.5f).body(BodyType::Dynamic));
  const GameEntity stain = sceneBox(engine, "Stain", Desc().at(0, 0, 0));
  engine.getComponentManager().addInPlace<Decal>(stain.id());
  const Entity floor = engine.find("Floor").id();
  steps.step(2, [&engine, stain, floor] {
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1));
    CHECK_EQ(decalsOf(engine).batches()[0].entity, floor);
    CHECK_EQ(engine.decalCount(), 0); // not one of the game's
    engine.clearDecals();
    engine.get<Transform>(stain.id()).position = glm::vec3(0, 9, 0);
  });
  steps.step(2, [&engine, stain] {
    CHECK(decalsOf(engine).batches().empty()); // off in the air
    engine.get<Transform>(stain.id()).position = glm::vec3(4.8f, 0, 0);
  });
  steps.step(2, [&engine, stain, floor] {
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
    CHECK(engine.findEntity("Painter") != -1);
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
  engine.play();
  steps.step(2, [&engine] {
    CHECK(engine.addDecal(at(glm::vec3(0.0f))) != 0);
    CHECK_EQ(engine.decalCount(), 1);
  });
  steps.step(2, [&engine] { engine.stop(); });
  steps.step(4, [&engine] {
    CHECK_EQ(engine.decalCount(), 0);
    CHECK_EQ(decalsOf(engine).batches().size(), size_t(1)); // the scene's own stays
  });
}
