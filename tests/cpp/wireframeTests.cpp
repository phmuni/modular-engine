// The wireframe (Toggle::Wireframe): edges and nothing between them, of plain and of cut-out models, and whole again
// once it is off.

#include "components/camera.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "rendering/resources/material.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <algorithm>

namespace {
// Of a small square there: how much of it is not the black behind
float covered(const Picture &picture, float x, float y, float reach) {
  constexpr int kSide = 40;
  int count = 0;
  for (int j = 0; j < kSide; ++j)
    for (int i = 0; i < kSide; ++i) {
      const glm::vec2 part = glm::vec2(i, j) / static_cast<float>(kSide - 1) * 2.0f - 1.0f;
      const glm::vec3 color = picture.at(x + part.x * reach, y + part.y * reach);
      count += std::max({color.x, color.y, color.z}) > 12.0f;
    }
  return static_cast<float>(count) / static_cast<float>(kSide * kSide);
}
} // namespace

TEST_CASE(wireframe_draws_the_edges_alone) {
  const std::string dir = testing::tempDir("wireframe");
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.graphics().setAmbient(glm::vec3(1.0f), 1.0f);
    engine.setToggle(Toggle::Bloom, false);
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    camera.fov = 60.0f;
    engine.create("Plain", Desc("box").at(-2, 0, -6).size(2));
    const GameEntity cutOut = engine.create("CutOut", Desc("box").at(2, 0, -6).size(2));
    ResourceSystem &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    uint32_t &material = engine.get<Model>(cutOut.id()).materialHandles.at(0);
    resources.ensureOwnMaterial(material);
    resources.getMaterial(material).setAlphaMode(AlphaMode::Mask);
  });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/whole.bmp"); });
  steps.step(2, [&engine]() { engine.setToggle(Toggle::Wireframe, true); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/edges.bmp"); });
  steps.step(2, [&engine]() { engine.setToggle(Toggle::Wireframe, false); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/after.bmp"); });
  steps.step(2, [dir]() {
    const Picture whole = readPicture(dir + "/whole.bmp"), edges = readPicture(dir + "/edges.bmp"),
                  after = readPicture(dir + "/after.bmp");
    for (const float x : {0.28f, 0.72f}) { // the middle of each box's front, which its diagonal crosses
      CHECK(covered(whole, x, 0.5f, 0.05f) > 0.99f);
      const float lines = covered(edges, x, 0.5f, 0.05f);
      CHECK(lines > 0.005f);
      CHECK(lines < 0.25f);
    }
    CHECK(after.pixels == whole.pixels);
  });
}
