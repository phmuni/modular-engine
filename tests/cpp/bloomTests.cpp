// The bloom's compute passes: at sizes their groups of 8 by 8 pixels do not divide, up to the last row and column.

#include "components/camera.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "testing.h"
#include <string>

// Something bright in the middle glows alike to its left and right, and above and below: at an odd size too
TEST_CASE(bloom_glows_evenly_at_sizes_that_are_not_multiples_of_its_groups) {
  const std::string dir = testing::tempDir("bloom");
  steps.step(0, [&engine]() {
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 0.0f, 6.0f), glm::vec3(0.0f));
    engine.create("Lamp", Desc("box").size(1.0f, 1.0f, 0.1f)).setEmission(glm::vec3(1.0f), 12.0f);
  });
  for (const glm::ivec2 size : {glm::ivec2(333, 211), glm::ivec2(641, 363)}) {
    const std::string name = dir + "/" + std::to_string(size.x);
    for (const bool on : {true, false}) {
      steps.step(3, [&engine, size, on]() {
        engine.setWindowSize(size.x, size.y);
        engine.setToggle(Toggle::Bloom, on);
      });
      steps.step(3, [&engine, name, on]() { engine.captureScreenshot(name + (on ? "on.bmp" : "off.bmp")); });
    }
    steps.step(2, [name]() {
      const Picture on = readPicture(name + "on.bmp"), off = readPicture(name + "off.bmp");
      const auto glow = [&](float x, float y) {
        const glm::vec3 more = on.at(x, y) - off.at(x, y);
        return more.r + more.g + more.b;
      };
      const float left = glow(0.42f, 0.5f), right = glow(0.58f, 0.5f), above = glow(0.5f, 0.36f),
                  below = glow(0.5f, 0.64f);
      CHECK(left > 10.0f && above > 10.0f);
      CHECK_NEAR(left, right, 0.15f * left);
      CHECK_NEAR(above, below, 0.15f * above);
      for (const float edge : {0.001f, 0.999f}) // and nothing odd at the borders
        CHECK(glow(edge, 0.5f) >= 0.0f && glow(edge, 0.5f) <= left && glow(0.5f, edge) >= 0.0f &&
              glow(0.5f, edge) <= above);
    });
  }
}
