// Temporal antialiasing: it smooths edges, of what stands still and of what moves with the camera after it; what moves
// leaves nothing behind; it knows what moved; and it can be turned on and off with the other options as frames are drawn.

#include "components/camera.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "picture.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "testing.h"
#include <cmath>
#include <fstream>
#include <glad/glad.h>
#include <memory>

namespace {
RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }

void look(Engine &engine, const glm::vec3 &from) {
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(from, from + glm::vec3(0.0f, 0.0f, -1.0f));
  camera.fov = 60.0f;
}

// A white ball on black, with nothing but ambient light: every pixel between the two is an edge
GameEntity ballScene(Engine &engine) {
  engine.setWindowSize(640, 360);
  engine.setMsaa(0);
  engine.setSsao(false);
  engine.setState(Toggle::Shadows, false);
  engine.setState(Toggle::Bloom, false);
  look(engine, glm::vec3(0.0f));
  return engine.create("Ball", Desc("models/sphere/sphere.obj").at(0, 0, -8));
}

float lightOf(const glm::vec3 &color) { return (color.x + color.y + color.z) / 3.0f; }

int edgePixels(const Picture &picture) {
  float full = 0.0f;
  for (const glm::vec3 &pixel : picture.pixels)
    full = std::max(full, lightOf(pixel));
  CHECK(full > 60.0f); // the ball is there
  int count = 0;
  for (const glm::vec3 &pixel : picture.pixels)
    count += lightOf(pixel) > full * 0.15f && lightOf(pixel) < full * 0.85f ? 1 : 0;
  return count;
}

// How suddenly the light changes from one pixel to the next
float steepness(const Picture &picture) {
  float sum = 0.0f;
  for (size_t i = 1; i < picture.pixels.size(); ++i) {
    const float change = lightOf(picture.pixels[i]) - lightOf(picture.pixels[i - 1]);
    sum += change * change;
  }
  CHECK(sum > 0.0f);
  return sum;
}

// How many pixels are lit in `picture` that have nothing lit within two pixels of them in `other`
int litAway(const Picture &picture, const Picture &other) {
  CHECK_EQ(picture.width, other.width);
  CHECK_EQ(picture.height, other.height);
  if (picture.pixels.size() != other.pixels.size())
    return -1;
  int count = 0;
  for (int y = 0; y < picture.height; ++y)
    for (int x = 0; x < picture.width; ++x) {
      if (lightOf(picture.pixels[size_t(y) * picture.width + x]) < 20.0f)
        continue;
      bool near = false;
      for (int j = std::max(y - 2, 0); j <= std::min(y + 2, picture.height - 1) && !near; ++j)
        for (int i = std::max(x - 2, 0); i <= std::min(x + 2, picture.width - 1) && !near; ++i)
          near = lightOf(other.pixels[size_t(j) * picture.width + i]) >= 20.0f;
      count += near ? 0 : 1;
    }
  return count;
}
} // namespace

TEST_CASE(taa_smooths_edges_and_goes_with_what_the_camera_follows) {
  auto ball = std::make_shared<GameEntity>();
  auto still = std::make_shared<int>(0);
  const std::string dir = testing::tempDir("taa_edges");
  CHECK(!engine.taa());
  steps.step(0, [&engine, ball]() { *ball = ballScene(engine); });
  steps.step(5, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(2, [&engine]() {
    engine.setTaa(true);
    CHECK(engine.taa());
  });
  steps.step(24, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(2, [&engine, dir, still]() {
    const int off = edgePixels(readPicture(dir + "/off.bmp"));
    *still = edgePixels(readPicture(dir + "/on.bmp"));
    CHECK(*still > 100);
    CHECK(off < *still / 10);
    CHECK_EQ(renderOf(engine).taaMovingModels(), 0);
  });
  // The ball and the camera move together: on the screen it stands still, and is as smooth as when it did
  for (int i = 1; i <= 24; ++i)
    steps.step(1, [&engine, ball, i, dir]() {
      const float x = 0.13f * static_cast<float>(i);
      engine.get<Transform>(ball->id()).position.x = x;
      look(engine, glm::vec3(x, 0.0f, 0.0f));
      if (i == 24)
        engine.captureScreenshot(dir + "/followed.bmp");
    });
  steps.step(1, [&engine, dir, still]() {
    CHECK(edgePixels(readPicture(dir + "/followed.bmp")) > *still * 7 / 10);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

// Sharpened, the edge of a ball before a gray sky is steeper, whether it goes through the display image (FXAA) or not; without TAA
// nothing is sharpened
TEST_CASE(taa_sharpness) {
  const std::string dir = testing::tempDir("taa_sharpness");
  auto shot = [&engine, dir](const char *name) {
    return [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp"); };
  };
  steps.step(0, [&engine]() {
    ballScene(engine);
    // Neither black nor white, which nothing is sharpened past
    engine.setSkyColor(glm::vec3(0.4f));
    engine.setAmbient(glm::vec3(1.0f), 0.3f);
    engine.get<Skybox>(engine.find("Sky").id()).environmentIntensity = 0.0f;
    engine.setTaaSharpness(0.0f);
  });
  steps.step(5, shot("off_soft"));
  steps.step(2, [&engine]() { engine.setTaaSharpness(1.0f); });
  steps.step(3, shot("off_sharp"));
  steps.step(2, [&engine]() { engine.setTaa(true); });
  steps.step(24, shot("sharp"));
  steps.step(2, [&engine]() { engine.setFxaa(true); });
  steps.step(8, shot("fxaa_sharp"));
  steps.step(2, [&engine]() { engine.setTaaSharpness(0.0f); });
  steps.step(8, shot("fxaa_soft"));
  steps.step(2, [&engine]() { engine.setFxaa(false); });
  steps.step(8, shot("soft"));
  steps.step(2, [dir]() {
    auto edges = [dir](const std::string &name) { return steepness(readPicture(dir + "/" + name + ".bmp")); };
    CHECK_EQ(edges("off_soft"), edges("off_sharp"));
    const float soft = edges("soft"), sharp = edges("sharp"), fxaaSoft = edges("fxaa_soft"), fxaaSharp = edges("fxaa_sharp");
    CHECK(sharp > soft * 1.2f);
    CHECK(fxaaSharp > fxaaSoft * 1.2f);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taa_leaves_no_trail) {
  auto ball = std::make_shared<GameEntity>();
  const std::string dir = testing::tempDir("taa_trail");
  steps.step(0, [&engine, ball]() { *ball = ballScene(engine); });
  steps.step(4, []() {});
  for (const bool on : {false, true}) {
    steps.step(1, [&engine, on]() { engine.setTaa(on); });
    // Across the picture, then at once to another place
    for (int i = 0; i < 20; ++i)
      steps.step(1, [&engine, ball, i, on, dir]() {
        engine.get<Transform>(ball->id()).position = glm::vec3(-2.0f + 0.2f * static_cast<float>(i), 0.0f, -8.0f);
        if (i == 19)
          engine.captureScreenshot(dir + (on ? "/on.bmp" : "/off.bmp"));
      });
    steps.step(2, [&engine, ball, on]() {
      CHECK_EQ(renderOf(engine).taaMovingModels(), 0); // it stopped
      engine.get<Transform>(ball->id()).position = glm::vec3(-3.0f, 1.0f, -8.0f);
    });
    steps.step(1, [&engine, on]() { CHECK_EQ(renderOf(engine).taaMovingModels(), on ? 1 : 0); });
    steps.step(4, [&engine, on, dir]() { engine.captureScreenshot(dir + (on ? "/jump_on.bmp" : "/jump_off.bmp")); });
    steps.step(2, []() {});
  }
  steps.step(1, [dir]() {
    for (const std::string name : {"/", "/jump_"}) {
      const Picture off = readPicture(dir + name + "off.bmp"), on = readPicture(dir + name + "on.bmp");
      CHECK_EQ(litAway(on, off), 0);
      CHECK_EQ(litAway(off, on), 0);
    }
  });
}

TEST_CASE(taa_knows_animated_models_move) {
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.setTaa(true);
    engine.create("Knight", Desc("models/knight/knight.glb").at(0, -1, -5));
  });
  steps.step(10, [&engine]() {
    CHECK_EQ(renderOf(engine).taaMovingModels(), 1); // the knight; the ball stands still
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taa_with_the_other_options) {
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.setTaa(true);
  });
  int wait = 2;
  for (const int samples : {2, 4, 0}) {
    steps.step(wait, [&engine, samples]() {
      engine.setMsaa(samples);
      engine.setFxaa(samples == 4);
      engine.setSsao(samples != 0);
      engine.setFsr(samples == 2);
      engine.setRenderScale(samples == 2 ? 0.6f : 1.0f);
    });
    wait = 3;
  }
  steps.step(3, [&engine]() {
    engine.setTaa(false);
    CHECK(!engine.taa());
  });
  steps.step(2, [&engine]() { engine.setTaa(true); });
  steps.step(3, [&engine]() {
    engine.setState(Toggle::Wireframe, true);
    engine.setState(Toggle::GammaCorrect, false);
  });
  steps.step(3, [&engine]() {
    CHECK(engine.taa());
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

namespace {
void writeShaderFile(const std::string &path, const char *content) {
  std::ofstream out(path);
  out << content;
}

const char *kSlideVertexShader = R"(
uniform float speed = 6.28318530718;
uniform float amplitude = 2.0;
void vertex(inout VertexData v) {
    v.position.x += sin(time * speed) * amplitude;
}
)";

// Compiles in the lit vertex shader (which declares `useInstancing`), fails in motion.vert
const char *kLitOnlyVertexShader = R"(
void vertex(inout VertexData v) {
    v.position.x += float(useInstancing) * 0.001;
}
)";
} // namespace

TEST_CASE(taa_follows_what_vertex_moves) {
  const std::string file = testing::tempDir("taa_vertex_moves") + "/slide.glsl";
  writeShaderFile(file, kSlideVertexShader);
  steps.step(0, [&engine, file]() {
    engine.setWindowSize(640, 360);
    engine.setMsaa(0);
    engine.setSsao(false);
    engine.setState(Toggle::Shadows, false);
    engine.setState(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    engine.setTaa(true);
    GameEntity quad = engine.create("Quad", Desc("box").at(0, 0, -8).size(1.0f, 1.0f, 0.1f));
    quad.setShader(file);
  });
  steps.step(5, [&engine]() {
    CHECK_EQ(renderOf(engine).taaMovingModels(), 1);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
  steps.step(1, [&engine]() { CHECK_EQ(renderOf(engine).taaMovingModels(), 1); });
  steps.step(1, [&engine]() { CHECK_EQ(renderOf(engine).taaMovingModels(), 1); });
}

TEST_CASE(taa_vertex_motion_leaves_no_trail) {
  const std::string dir = testing::tempDir("taa_vertex_trail");
  const std::string file = dir + "/slide.glsl";
  writeShaderFile(file, kSlideVertexShader);
  steps.step(0, [&engine, file]() {
    engine.setWindowSize(640, 360);
    engine.setMsaa(0);
    engine.setSsao(false);
    engine.setState(Toggle::Shadows, false);
    engine.setState(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    GameEntity quad = engine.create("Quad", Desc("box").at(0, 0, -8).size(1.0f, 1.0f, 0.1f));
    quad.setShader(file);
  });
  // Capture at frame 20 with TAA off, then turn TAA on and capture 60 frames (one full 1s period) later
  steps.step(20, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { engine.setTaa(true); });
  steps.step(59, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(2, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp"), on = readPicture(dir + "/on.bmp");
    CHECK_EQ(litAway(on, off), 0);
    CHECK_EQ(litAway(off, on), 0);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taa_vertex_motion_compile_failure_falls_back) {
  const std::string dir = testing::tempDir("taa_vertex_fail");
  const std::string file = dir + "/lit_only.glsl";
  writeShaderFile(file, kLitOnlyVertexShader);
  steps.step(0, [&engine, file]() {
    engine.setWindowSize(640, 360);
    engine.setMsaa(0);
    engine.setSsao(false);
    engine.setState(Toggle::Shadows, false);
    engine.setState(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    engine.setTaa(true);
    GameEntity quad = engine.create("Quad", Desc("box").at(0, 0, -8).size(1.5f, 1.5f, 0.1f));
    quad.setShader(file);
  });
  steps.step(4, [&engine, file]() {
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    const CustomShader *custom = resources.findCustomShader(file);
    CHECK(custom != nullptr);
    CHECK(custom->ok);
    CHECK(custom->motionFailed);
    CHECK_EQ(custom->motionHandle, 0u);
    Shader::resetCompileStats();
  });
  steps.step(4, [&engine, dir]() {
    // Must not keep recompiling/logging on subsequent frames
    CHECK_EQ(Shader::takeCompileStats().programs, 0);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
    engine.captureScreenshot(dir + "/fallback.bmp");
  });
  steps.step(2, [dir]() {
    const Picture pic = readPicture(dir + "/fallback.bmp");
    float brightest = 0.0f;
    for (const glm::vec3 &p : pic.pixels)
      brightest = std::max(brightest, lightOf(p));
    CHECK(brightest > 40.0f); // the quad still renders
  });
}
