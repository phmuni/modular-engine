// Far models: what the baker makes of some meshes (fewer triangles, the right colors, instances in place, mirrored ones
// the right way out), and in the engine: drawn instead of what it stands for when far, not when near, kept by scenes,
// stale when something changes, undone.

#include "components/camera.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "rendering/farModelBaker.h"
#include "systems/app/stateSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <memory>

namespace {
const RenderStats &statsOf(Engine &engine) {
  return engine.getSystemManager().getSystem<RenderSystem>().getRenderer().getLastFrameStats();
}

void look(Engine &engine, const glm::vec3 &from, const glm::vec3 &target) {
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(from, target);
  camera.fov = 60.0f;
  camera.viewDistance = 1000.0f;
}

// A sphere, its surface split in rings and sectors
FarModelSource::Kind sphere(int rings, uint32_t material) {
  FarModelSource::Kind kind;
  for (int y = 0; y <= rings; ++y)
    for (int x = 0; x <= rings * 2; ++x) {
      const float u = static_cast<float>(x) / (rings * 2), v = static_cast<float>(y) / rings;
      const float a = u * 6.2831853f, b = v * 3.1415927f;
      const glm::vec3 p(std::sin(b) * std::cos(a), std::cos(b), std::sin(b) * std::sin(a));
      kind.vertices.push_back({p, p, {u, v}, material});
    }
  for (int y = 0; y < rings; ++y)
    for (int x = 0; x < rings * 2; ++x) {
      const uint32_t a = static_cast<uint32_t>(y * (rings * 2 + 1) + x), b = a + 1, c = a + rings * 2 + 1, d = c + 1;
      for (uint32_t i : {a, b, c, b, d, c})
        kind.indices.push_back(i);
    }
  return kind;
}

// The far entity, with a village of spheres and boxes around it, in a group
struct Village {
  Entity group = -1, far = -1;
  std::vector<Entity> models;
};

Village makeVillage(Engine &engine) {
  Village village;
  village.group = engine.entities().create("Village").withTransform(glm::vec3(0.0f)).build();
  for (int i = 0; i < 6; ++i) {
    const glm::vec3 at((i % 3) * 4.0f - 4.0f, 0.0f, (i / 3) * 4.0f);
    const Entity model = engine.entities()
                             .create("House")
                             .withModel(i % 2 ? "models/sphere/sphere.obj" : "models/box/box.obj", at)
                             .withParent(village.group)
                             .build();
    engine.get<Model>(model).staticMode = StaticMode::Yes;
    village.models.push_back(model);
  }
  village.far = engine.entities()
                    .create("Far")
                    .withTransform(glm::vec3(0.0f))
                    .withComponent<FarModel>()
                    .withParent(village.group)
                    .build();
  FarModel &far = engine.get<FarModel>(village.far);
  far.distance = 50.0f;
  far.bakedPath = testing::tempDir("far") + "/far_1_0000.glb"; // where the bake writes, beside it
  return village;
}
} // namespace

// What it stands for: the static models of its group, not the moving, hidden or animated ones, nor those outside it;
// outside any group, the static models of all its scene
TEST_CASE(far_model_stands_for_its_group_or_its_scene) {
  const Village village = makeVillage(engine);
  std::vector<Entity> expected = village.models;
  std::sort(expected.begin(), expected.end());
  const Entity moving = engine.entities()
                            .create("Cart")
                            .withModel("models/box/box.obj", glm::vec3(2, 0, 2))
                            .withParent(village.group)
                            .build();
  engine.get<Model>(moving).staticMode = StaticMode::No;
  const Entity hidden = engine.entities()
                            .create("Shed")
                            .withModel("models/box/box.obj", glm::vec3(3, 0, 3))
                            .withParent(village.group)
                            .build();
  engine.get<Model>(hidden).staticMode = StaticMode::Yes;
  engine.getComponentManager().addInPlace<Hidden>(hidden);
  const Entity outside = engine.entities().create("Tower").withModel("models/box/box.obj", glm::vec3(30, 0, 0)).build();
  engine.get<Model>(outside).staticMode = StaticMode::Yes;
  CHECK(engine.editing().farModelStandsFor(village.far) == expected);

  const Entity loose =
      engine.entities().create("Loose").withTransform(glm::vec3(0.0f)).withComponent<FarModel>().build();
  const std::vector<Entity> all = engine.editing().farModelStandsFor(loose);
  CHECK(std::find(all.begin(), all.end(), outside) != all.end());
  for (Entity model : village.models)
    CHECK(std::find(all.begin(), all.end(), model) != all.end());
  CHECK(std::find(all.begin(), all.end(), moving) == all.end());
  CHECK(std::find(all.begin(), all.end(), hidden) == all.end());
  CHECK(engine.editing().farModelStandsFor(village.models[0]).empty()); // not a far model
}

TEST_CASE(far_model_baker_simplifies_and_paints) {
  FarModelSource source;
  source.textureSize = 256;
  source.detail = 0.1f;
  source.materials.resize(2);
  source.materials[0].color = glm::vec4(0.8f, 0.1f, 0.1f, 1.0f);
  source.materials[1].image = 0;
  source.materials[1].emission = glm::vec3(1.0f, 0.5f, 0.0f);
  source.materials[1].emissionStrength = 3.0f;
  source.images.push_back({2, 2, std::vector<glm::u8vec4>(4, glm::u8vec4(20, 200, 40, 255))});
  source.kinds = {sphere(40, 0), sphere(40, 1)};
  source.instances.push_back({0, glm::mat4(1.0f)});
  source.instances.push_back(
      {0, glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(10, 0, 0)), glm::vec3(-2, 2, 2))});
  source.instances.push_back({1, glm::translate(glm::mat4(1.0f), glm::vec3(0, 10, 0))});
  const FarModelResult result = makeFarModel(source);
  CHECK(!result.empty());
  if (result.empty())
    return;
  const size_t before = source.kinds[0].indices.size() / 3 * 3, after = result.indices.size() / 3;
  CHECK(after < before / 5 && after > 60);
  CHECK(result.width <= 256 && result.height <= 256);
  CHECK_EQ(result.color.size(), size_t(result.width) * result.height);
  CHECK_EQ(result.emission.size(), result.color.size());
  CHECK_NEAR(result.emissionStrength, 3.0f, 1e-5f);
  glm::vec3 low(1e9f), high(-1e9f);
  int outward = 0, red = 0, green = 0, wrong = 0;
  for (size_t i = 0; i + 2 < result.indices.size(); i += 3) {
    const auto &a = result.vertices[result.indices[i]], &b = result.vertices[result.indices[i + 1]],
               &c = result.vertices[result.indices[i + 2]];
    const glm::vec3 middle = (a.position + b.position + c.position) / 3.0f;
    const glm::vec3 center = middle.x > 5.0f   ? glm::vec3(10, 0, 0)
                             : middle.y > 5.0f ? glm::vec3(0, 10, 0)
                                               : glm::vec3(0.0f);
    outward += glm::dot(glm::cross(b.position - a.position, c.position - a.position), middle - center) > 0.0f;
    for (const auto *vertex : {&a, &b, &c}) {
      low = glm::min(low, vertex->position);
      high = glm::max(high, vertex->position);
    }
    const glm::vec2 uv = (a.uv + b.uv + c.uv) / 3.0f;
    const size_t at = std::min(static_cast<size_t>(uv.y * result.height), size_t(result.height - 1)) * result.width +
                      std::min(static_cast<size_t>(uv.x * result.width), size_t(result.width - 1));
    const glm::u8vec4 color = result.color[at];
    if (center.y > 5.0f) {
      green += std::abs(color.y - 200) < 4 && std::abs(color.x - 20) < 4;
      wrong += result.emission[at].x < 250;
    } else {
      red += std::abs(color.x - 204) < 4 && std::abs(color.y - 26) < 4;
      wrong += result.emission[at].x > 5;
    }
  }
  CHECK_EQ(red + green, static_cast<int>(after));
  CHECK_EQ(wrong, 0);
  CHECK_EQ(outward, static_cast<int>(after));
  CHECK_NEAR(low, glm::vec3(-1.0f, -2.0f, -2.0f), 0.1f);
  CHECK_NEAR(high, glm::vec3(12.0f, 11.0f, 2.0f), 0.1f);

  CHECK(makeFarModel(FarModelSource()).empty());
  source.instances.clear();
  CHECK(makeFarModel(source).empty());
  CHECK(!writeFarModel(testing::tempDir("far") + "/nothing.glb", FarModelResult()));
}

TEST_CASE(far_model_takes_the_place_of_many) {
  engine.setWindowSize(640, 360);
  engine.graphics().setSsao(false);
  engine.graphics().setSsr(false);
  engine.graphics().setImpostors(false);
  engine.setToggle(Toggle::Shadows, false);
  engine.entities()
      .create("Sun")
      .withTransform(glm::vec3(0.0f))
      .withLight(Light::directional(glm::vec3(-0.4f, -1.0f, -0.6f)))
      .build();
  const Village village = makeVillage(engine);
  look(engine, glm::vec3(0.0f, 10.0f, 80.0f), glm::vec3(0.0f));
  const std::string dir = testing::tempDir("far_images");
  steps.step(4, [&engine, dir] { engine.captureScreenshot(dir + "/real.bmp", 0.0f, false); });
  steps.step(2, [&engine, village] {
    CHECK(!engine.has<Model>(village.far));
    CHECK(engine.editing().bakeFarModel(village.far));
    CHECK(engine.has<Model>(village.far));
    CHECK(std::filesystem::exists(engine.get<FarModel>(village.far).bakedPath));
    CHECK(!engine.editing().isFarModelStale(village.far));
    CHECK(!engine.editing().bakeFarModel(village.models[0])); // not one
  });
  steps.step(3, [&engine, village, dir] {
    CHECK(engine.get<FarModel>(village.far).shown);
    CHECK(engine.get<Model>(village.far).farState == FarState::StandIn);
    for (Entity model : village.models)
      CHECK(engine.get<Model>(model).farState == FarState::StoodInFor);
    CHECK_EQ(statsOf(engine).drawCalls > 0 ? statsOf(engine).meshesDrawn : -1, 1);
    engine.captureScreenshot(dir + "/far.bmp", 0.0f, false);
    const auto hit =
        engine.physics().raycastModels(glm::vec3(-4.0f, 20.0f, 0.0f), glm::vec3(0, -1, 0)); // what is there itself
    CHECK(hit && hit->entity == village.models[0]);
  });
  steps.step(2, [&engine, dir] {
    SDL_Surface *a = SDL_LoadBMP((dir + "/real.bmp").c_str()), *b = SDL_LoadBMP((dir + "/far.bmp").c_str());
    CHECK(a && b && a->w == b->w && a->h == b->h);
    if (a && b) {
      int different = 0, lit = 0;
      for (int y = 0; y < a->h; ++y)
        for (int x = 0; x < a->w; ++x) {
          Uint8 p[4], q[4];
          SDL_ReadSurfacePixel(a, x, y, &p[0], &p[1], &p[2], &p[3]);
          SDL_ReadSurfacePixel(b, x, y, &q[0], &q[1], &q[2], &q[3]);
          lit += p[0] + p[1] + p[2] > 60;
          different += std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) > 120;
        }
      CHECK(lit > 100);
      CHECK(different < lit / 5);
    }
    SDL_DestroySurface(a);
    SDL_DestroySurface(b);
    look(engine, glm::vec3(0.0f, 5.0f, 30.0f), glm::vec3(0.0f));
  });
  steps.step(3, [&engine, village] {
    CHECK(!engine.get<FarModel>(village.far).shown);
    CHECK(engine.get<Model>(village.far).farState == FarState::StandInAway);
    CHECK(engine.get<Model>(village.models[0]).farState == FarState::None);
    CHECK_EQ(statsOf(engine).meshesDrawn, 6);
    engine.get<Transform>(village.models[0]).position.x += 1.0f;
    CHECK(engine.editing().isFarModelStale(village.far));
    look(engine, glm::vec3(0.0f, 10.0f, 80.0f), glm::vec3(0.0f));
    engine.getComponentManager().addInPlace<Hidden>(village.far);
  });
  // Hidden, it stands for nothing
  steps.step(3, [&engine, village] {
    CHECK_EQ(statsOf(engine).meshesDrawn, 6);
    engine.getComponentManager().removeComponent<Hidden>(village.far);
    engine.entity(village.far).destroy();
  });
  steps.step(3, [&engine, village] {
    CHECK(engine.get<Model>(village.models[0]).farState == FarState::None);
    CHECK_EQ(statsOf(engine).meshesDrawn, 6);
  });
}

// What stands for an area that is not loaded is seen from anywhere
TEST_CASE(far_model_of_an_area_and_scene_files) {
  engine.graphics().setSsao(false);
  engine.graphics().setSsr(false);
  const Village village = makeVillage(engine);
  look(engine, glm::vec3(0.0f, 5.0f, 20.0f), glm::vec3(0.0f));
  CHECK(engine.editing().bakeFarModel(village.far));
  const std::string scene = testing::tempDir("far_scene") + "/scene.json";
  steps.step(3, [&engine, village, scene] {
    CHECK(engine.get<Model>(village.far).farState == FarState::StandInAway);
    engine.get<FarModel>(village.far).area = "scenes/not_open.json";
    engine.get<FarModel>(village.far).distance = 123.0f;
  });
  steps.step(3, [&engine, village, scene] {
    CHECK(engine.get<FarModel>(village.far).shown);
    CHECK(engine.get<Model>(village.models[0]).farState == FarState::None);
    CHECK(!engine.editing().isFarModelStale(village.far)); // no telling
    CHECK(!engine.editing().bakeFarModel(village.far));
    engine.get<FarModel>(village.far).area.clear();
    CHECK(testing::saveWholeScene(engine, scene));
    engine.loadScene(scene);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene loads", 600,
              [&engine] {
                const GameEntity far = engine.find("Far");
                CHECK(far.valid());
                if (far.valid()) {
                  CHECK(engine.has<Model>(far.id()));
                  CHECK_EQ(engine.get<FarModel>(far.id()).distance, 123.0f);
                  CHECK(!engine.editing().isFarModelStale(far.id()));
                }
              });
}

// The editor shows a bake in the background as it goes on, and says how it ended
TEST_CASE(far_model_bake_shows_in_the_editor) {
  const auto status = [&engine]() { return engine.getSystemManager().getSystem<EditorUISystem>().statusMessage(); };
  auto seen = std::make_shared<bool>(false);
  steps.step(0, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true); });
  steps.step(3, [&engine]() {
    const Village village = makeVillage(engine);
    CHECK(engine.editing().startFarModelBake(village.far));
    CHECK(engine.editing().isBakingFarModel());
  });
  // A small one may be over before the next frame draws it: what is checked is that one still going on is shown
  steps.until(
      [&engine, status, seen]() {
        if (engine.editing().isBakingFarModel() && *seen) {
          const ImGuiWindow *window = ImGui::FindWindowByName("Baking");
          CHECK(window && window->Active); // drawn in the frame before this one
        }
        *seen = engine.editing().isBakingFarModel();
        return status().find("Far model baked in") != std::string::npos;
      },
      "the end to be told", 600);
  steps.step(1, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false); });
}
