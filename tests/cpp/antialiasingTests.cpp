// Antialiasing and upscaling through the C++ API (the Lua side is tests/lua/antialiasing.lua): the defaults, clamping,
// changing MSAA, FXAA and FSR while frames are drawn, the cut-out shader flag for alpha-to-coverage, and the resolved
// scene depth that later passes read. No pixel is compared with a stored one: the GPU decides what MSAA gives.

#include "components/camera.h"
#include "describe.h"
#include "engine/engine.h"
#include "gpu/gpu.h"
#include "picture.h"
#include "rendering/graphicsSettings.h"
#include "rendering/resources/customShader.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <cmath>
#include <memory>

TEST_CASE(antialiasing_defaults_and_clamping) {
  const AntialiasingSettings defaults;
  CHECK_EQ(defaults.msaa, 2);
  CHECK(!defaults.fxaa);
  CHECK(!defaults.fsr);
  CHECK_NEAR(defaults.fsrSharpness, 0.2f, 1e-6f);

  const int two = gpu::samplesFor(2); // 4 on a GPU without 2
  CHECK_EQ(engine.graphics().msaa(), two);
  CHECK(!engine.graphics().fxaa());
  CHECK(!engine.graphics().fsr());
  CHECK_NEAR(engine.graphics().fsrSharpness(), 0.2f, 1e-6f);

  engine.graphics().setMsaa(0);
  CHECK_EQ(engine.graphics().msaa(), 0);
  engine.graphics().setMsaa(3);
  CHECK_EQ(engine.graphics().msaa(), two);
  engine.graphics().setMsaa(64);
  CHECK(engine.graphics().msaa() >= 2 && engine.graphics().msaa() <= 8);
  engine.graphics().setFsrSharpness(5.0f);
  CHECK_NEAR(engine.graphics().fsrSharpness(), 2.0f, 1e-6f);
  engine.graphics().setFsrSharpness(-5.0f);
  CHECK_NEAR(engine.graphics().fsrSharpness(), 0.0f, 1e-6f);
  CHECK_NEAR(engine.graphics().taaSharpness(), 0.5f, 1e-6f);
  engine.graphics().setTaaSharpness(5.0f);
  CHECK_NEAR(engine.graphics().taaSharpness(), 1.0f, 1e-6f);
  engine.graphics().setTaaSharpness(-5.0f);
  CHECK_NEAR(engine.graphics().taaSharpness(), 0.0f, 1e-6f);
  engine.graphics().setTaaSharpness(std::nanf(""));
  CHECK_NEAR(engine.graphics().taaSharpness(), 0.5f, 1e-6f);
  engine.graphics().setMsaa(2);
  engine.graphics().setFsrSharpness(0.2f);
}

TEST_CASE(antialiasing_changes_while_rendering) {
  auto size = std::make_shared<glm::ivec2>();
  steps.step(2, [&engine, size]() {
    *size = engine.graphics().renderResolution(); // known once frames have run
    engine.graphics().setMsaa(4);
    engine.graphics().setFxaa(true);
    CHECK_EQ(engine.graphics().renderResolution().x, size->x); // MSAA never changes the scene's size
  });
  steps.step(2, [&engine]() {
    engine.graphics().setFsr(true);
    engine.graphics().setRenderScale(0.5f);
  });
  steps.step(2, [&engine]() { engine.graphics().setMsaa(0); });
  steps.step(2, [&engine]() {
    engine.graphics().setRenderScale(1.0f);
    engine.graphics().setMsaa(8);
  });
  steps.step(2, [&engine, size]() {
    CHECK(engine.graphics().fsr());
    CHECK(engine.graphics().fxaa());
    CHECK_EQ(engine.graphics().renderResolution().y, size->y);
    CHECK(engine.graphics().msaa() >= 2);
  });
}

TEST_CASE(antialiasing_resolved_depth_texture) {
  Renderer &renderer = engine.getSystemManager().getSystem<RenderSystem>().getRenderer();
  steps.step(2, [&renderer]() {
    CHECK(bool(renderer.postProcess().sceneDepth()));
    CHECK(bool(renderer.postProcess().sceneColor()));
  });
  steps.step(1, [&engine, &renderer]() {
    engine.graphics().setMsaa(0);
    CHECK(bool(renderer.postProcess().sceneDepth())); // single-sample too, with or without MSAA
  });
}

TEST_CASE(antialiasing_cut_out_shaders) {
  // cutBelow() marks a custom shader for alpha-to-coverage; a plain discard does not
  const CustomShaderCode dissolve = parseCustomShader("void surface(inout Surface s) { cutBelow(s.alpha, 0.5); }");
  CHECK(dissolve.error.empty());
  CHECK(dissolve.cutout);
  const CustomShaderCode hard = parseCustomShader("void surface(inout Surface s) { if (s.alpha < 0.5) discard; }");
  CHECK(!hard.cutout);
  const CustomShaderCode commented = parseCustomShader("void surface(inout Surface s) { /* cutBelow(1.0, 0.5); */ }");
  CHECK(!commented.cutout);
  const CustomShaderCode blended =
      parseCustomShader("#pragma blend\nvoid surface(inout Surface s) { cutBelow(1.0, 0.5); }");
  CHECK(!blended.cutout); // blending draws never use it
}

// Leaves drawn depth first look as they do drawn at once, cut hard or smoothed by alpha-to-coverage
TEST_CASE(antialiasing_cut_outs_depth_first) {
  const std::string dir = testing::tempDir("cut_outs");
  auto shot = [&engine, dir](const std::string &name) {
    return [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp"); };
  };
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.get<Camera>(engine.find("TestCamera").id())
        .lookAt(glm::vec3(0.0f, 4.0f, 12.0f), glm::vec3(0.0f, 4.0f, 0.0f));
    engine.graphics().setAmbient(glm::vec3(1.0f), 0.5f);
    for (int i = 0; i < 3; ++i) // one behind the other
      engine.create("Tree", Desc("models/tree/oak_a.glb").at(0.4f * i, 0, -2.0f * i));
    engine.create("Pine", Desc("models/tree/pine.glb").at(3, 0, 1));
  });
  for (const int samples : {0, 2, 4}) {
    const std::string name = std::to_string(samples);
    steps.step(10, [&engine, samples]() { engine.graphics().setMsaa(samples); });
    steps.step(3, shot(name + "_on"));
    steps.step(2, [&engine]() { engine.getSystemManager().getSystem<RenderSystem>().setCutOutDepthFirst(false); });
    steps.step(3, shot(name + "_off"));
    steps.step(2, [&engine]() { engine.getSystemManager().getSystem<RenderSystem>().setCutOutDepthFirst(true); });
  }
  steps.step(2, [dir]() {
    for (const std::string name : {"0", "2", "4"}) {
      const Picture on = readPicture(dir + "/" + name + "_on.bmp"), off = readPicture(dir + "/" + name + "_off.bmp");
      CHECK_EQ(on.pixels.size(), off.pixels.size());
      size_t drawn = 0, different = 0;
      for (size_t i = 0; i < std::min(on.pixels.size(), off.pixels.size()); ++i) {
        drawn += on.pixels[i] != on.pixels[0] ? 1 : 0;
        const glm::vec3 change = glm::abs(on.pixels[i] - off.pixels[i]);
        different += std::max(change.x, std::max(change.y, change.z)) > 8.0f ? 1 : 0;
      }
      CHECK(drawn > on.pixels.size() / 20); // the trees are there
      CHECK(different <= drawn / 1000);     // where two leaves are exactly as far, either may show
    }
  });
}
