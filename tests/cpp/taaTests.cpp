// Temporal antialiasing: it smooths edges, of what stands still and of what moves with the camera after it; what moves
// leaves nothing behind; it knows what moved; and it can be turned on and off with the other options as frames are
// drawn.

#include "components/camera.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "systems/app/stateSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <cmath>
#include <cstdio>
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
  engine.graphics().setMsaa(0);
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  engine.setToggle(Toggle::Bloom, false);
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
  CHECK(!engine.graphics().taa());
  steps.step(0, [&engine, ball]() { *ball = ballScene(engine); });
  steps.step(5, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(2, [&engine]() {
    engine.graphics().setTaa(true);
    CHECK(engine.graphics().taa());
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
  steps.step(1, [dir, still]() {
    CHECK(edgePixels(readPicture(dir + "/followed.bmp")) > *still * 7 / 10);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

// Sharpened, the edge of a ball before a gray sky is steeper, whether it goes through the display image (FXAA) or not;
// without TAA nothing is sharpened
TEST_CASE(taa_sharpness) {
  const std::string dir = testing::tempDir("taa_sharpness");
  auto shot = [&engine, dir](const char *name) {
    return [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp"); };
  };
  steps.step(0, [&engine]() {
    ballScene(engine);
    // Neither black nor white, which nothing is sharpened past
    engine.graphics().setSkyColor(glm::vec3(0.4f));
    engine.graphics().setAmbient(glm::vec3(1.0f), 0.3f);
    engine.get<Skybox>(engine.find("Sky").id()).environmentIntensity = 0.0f;
    engine.graphics().setTaaSharpness(0.0f);
  });
  steps.step(5, shot("off_soft"));
  steps.step(2, [&engine]() { engine.graphics().setTaaSharpness(1.0f); });
  steps.step(3, shot("off_sharp"));
  steps.step(2, [&engine]() { engine.graphics().setTaa(true); });
  steps.step(24, shot("sharp"));
  steps.step(2, [&engine]() { engine.graphics().setFxaa(true); });
  steps.step(8, shot("fxaa_sharp"));
  steps.step(2, [&engine]() { engine.graphics().setTaaSharpness(0.0f); });
  steps.step(8, shot("fxaa_soft"));
  steps.step(2, [&engine]() { engine.graphics().setFxaa(false); });
  steps.step(8, shot("soft"));
  steps.step(2, [dir]() {
    auto edges = [dir](const std::string &name) { return steepness(readPicture(dir + "/" + name + ".bmp")); };
    CHECK_EQ(edges("off_soft"), edges("off_sharp"));
    const float soft = edges("soft"), sharp = edges("sharp"), fxaaSoft = edges("fxaa_soft"),
                fxaaSharp = edges("fxaa_sharp");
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
    steps.step(1, [&engine, on]() { engine.graphics().setTaa(on); });
    // Across the picture, then at once to another place
    for (int i = 0; i < 20; ++i)
      steps.step(1, [&engine, ball, i, on, dir]() {
        engine.get<Transform>(ball->id()).position = glm::vec3(-2.0f + 0.2f * static_cast<float>(i), 0.0f, -8.0f);
        if (i == 19)
          engine.captureScreenshot(dir + (on ? "/on.bmp" : "/off.bmp"));
      });
    steps.step(2, [&engine, ball]() {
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
    engine.graphics().setTaa(true);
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
    engine.graphics().setTaa(true);
  });
  int wait = 2;
  for (const int samples : {2, 4, 0}) {
    steps.step(wait, [&engine, samples]() {
      engine.graphics().setMsaa(samples);
      engine.graphics().setFxaa(samples == 4);
      engine.graphics().setSsao(samples != 0);
      engine.graphics().setFsr(samples == 2);
      engine.graphics().setRenderScale(samples == 2 ? 0.6f : 1.0f);
    });
    wait = 3;
  }
  steps.step(3, [&engine]() {
    engine.graphics().setTaa(false);
    CHECK(!engine.graphics().taa());
  });
  steps.step(2, [&engine]() { engine.graphics().setTaa(true); });
  steps.step(3, [&engine]() {
    engine.setToggle(Toggle::Wireframe, true);
    engine.setToggle(Toggle::GammaCorrect, false);
  });
  steps.step(3, [&engine]() {
    CHECK(engine.graphics().taa());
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

// High-frequency dark pattern on a wall so neighborhood variance clipping alone admits a ghost when uncovered
const char *kDarkPatternWallShader = R"(
void surface(inout Surface s) {
    float c = mod(floor(s.uv.x * 64.0) + floor(s.uv.y * 64.0), 2.0);
    s.albedo = mix(vec3(0.02), vec3(0.6), c);
}
)";
} // namespace

TEST_CASE(taa_follows_what_vertex_moves) {
  const std::string file = testing::tempDir("taa_vertex_moves") + "/slide.glsl";
  writeShaderFile(file, kSlideVertexShader);
  steps.step(0, [&engine, file]() {
    engine.setWindowSize(640, 360);
    engine.graphics().setMsaa(0);
    engine.graphics().setSsao(false);
    engine.setToggle(Toggle::Shadows, false);
    engine.setToggle(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    engine.graphics().setTaa(true);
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
    engine.graphics().setMsaa(0);
    engine.graphics().setSsao(false);
    engine.setToggle(Toggle::Shadows, false);
    engine.setToggle(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    GameEntity quad = engine.create("Quad", Desc("box").at(0, 0, -8).size(1.0f, 1.0f, 0.1f));
    quad.setShader(file);
  });
  // Capture at frame 20 with TAA off, then turn TAA on and capture 60 frames (one full 1s period) later
  steps.step(20, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { engine.graphics().setTaa(true); });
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
    engine.graphics().setMsaa(0);
    engine.graphics().setSsao(false);
    engine.setToggle(Toggle::Shadows, false);
    engine.setToggle(Toggle::Bloom, false);
    look(engine, glm::vec3(0.0f));
    engine.graphics().setTaa(true);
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

TEST_CASE(taa_uncovered_background_has_no_ghost) {
  const std::string dir = testing::tempDir("taa_disocclusion");
  const std::string wallShader = dir + "/wall.glsl";
  writeShaderFile(wallShader, kDarkPatternWallShader);
  auto ball = std::make_shared<GameEntity>();
  steps.step(0, [&engine, ball, wallShader]() {
    engine.setWindowSize(640, 360);
    engine.graphics().setMsaa(0);
    engine.graphics().setSsao(false);
    engine.setToggle(Toggle::Shadows, false);
    engine.setToggle(Toggle::Bloom, false);
    engine.graphics().setAmbient(glm::vec3(1.0f), 1.0f);
    look(engine, glm::vec3(0.0f));
    GameEntity wall = engine.create("Wall", Desc("box").at(0, 0, -12).size(24.0f, 14.0f, 0.2f));
    wall.setShader(wallShader);
    CHECK(engine.getSystemManager().getSystem<ResourceSystem>().findCustomShader(wallShader)->ok);
    *ball = engine.create("Ball", Desc("models/sphere/sphere.obj").at(0, 0, -5).color(1.0f, 1.0f, 1.0f));
    engine.graphics().setTaa(true);
  });
  // Warm up TAA with the bright ball in front of the center of the dark wall
  steps.step(16, [&engine, ball]() {
    // Move the ball away quickly (~1/3+ of the screen) and stop
    engine.get<Transform>(ball->id()).position = glm::vec3(4.5f, 0.0f, -5.0f);
  });
  // Capture two frames after it stopped (with TAA on), then capture TAA-off reference at the same resting state
  steps.step(2, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [&engine]() { engine.graphics().setTaa(false); });
  steps.step(2, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(2, [dir]() {
    const Picture on = readPicture(dir + "/on.bmp");
    const Picture off = readPicture(dir + "/off.bmp");
    CHECK_EQ(on.width, off.width);
    CHECK_EQ(on.height, off.height);
    // The central region where the ball was (away from its new position on the right). Variance clipping keeps a
    // ghost inside the fine pattern's own range, so no single pixel stands out; but it holds every pixel at the bright
    // side of that range, which lifts the region's mean. The current sample alone (what depth rejection gives) only
    // blurs the pattern a little, which leaves the mean where the TAA-off picture has it.
    const int x0 = on.width / 2 - 40, x1 = on.width / 2 + 40;
    const int y0 = on.height / 2 - 40, y1 = on.height / 2 + 40;
    double sumOn = 0.0, sumOff = 0.0;
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        sumOn += lightOf(on.pixels[size_t(y) * on.width + x]);
        sumOff += lightOf(off.pixels[size_t(y) * off.width + x]);
      }
    const double count = double(x1 - x0 + 1) * double(y1 - y0 + 1);
    const double lift = (sumOn - sumOff) / count;
    std::printf("[taa_uncovered_background_has_no_ghost] mean light on %.2f, off %.2f\n", sumOn / count,
                sumOff / count);
    CHECK(lift < 3.0);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

namespace {
const char *kFineCheckerShader = R"(
void surface(inout Surface s) {
    float c = mod(floor(s.uv.x * 48.0) + floor(s.uv.y * 48.0), 2.0);
    s.albedo = mix(vec3(0.08), vec3(0.85), c);
}
)";

float meanAbsDiff(const Picture &a, const Picture &b) {
  CHECK_EQ(a.width, b.width);
  CHECK_EQ(a.height, b.height);
  if (a.pixels.size() != b.pixels.size() || a.pixels.empty())
    return 1e9f;
  double sum = 0.0;
  for (size_t i = 0; i < a.pixels.size(); ++i) {
    const glm::vec3 d = glm::abs(a.pixels[i] - b.pixels[i]);
    sum += (d.x + d.y + d.z) / 3.0;
  }
  return static_cast<float>(sum / static_cast<double>(a.pixels.size()));
}
} // namespace

TEST_CASE(taau_reconstructs_at_display_size) {
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.graphics().setRenderScale(0.5f);
    engine.graphics().setTaa(true);
  });
  steps.step(3, [&engine]() {
    auto &rs = renderOf(engine);
    auto &renderer = rs.getRenderer();
    CHECK(rs.taaUpscaling());
    CHECK_EQ(rs.taaHistorySize().x, renderer.getViewWidth());
    CHECK_EQ(rs.taaHistorySize().y, renderer.getViewHeight());
    CHECK(renderer.getRenderWidth() < renderer.getViewWidth());
    engine.graphics().setRenderScale(1.0f);
  });
  steps.step(3, [&engine]() {
    CHECK(!renderOf(engine).taaUpscaling());
    engine.graphics().setRenderScale(0.5f);
    engine.graphics().setTaa(false);
  });
  steps.step(3, [&engine]() {
    CHECK(!renderOf(engine).taaUpscaling());
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taau_is_sharper_than_fsr_at_the_same_scale) {
  const std::string dir = testing::tempDir("taau_sharpness");
  const std::string checkerFile = dir + "/checker.glsl";
  writeShaderFile(checkerFile, kFineCheckerShader);
  steps.step(0, [&engine, checkerFile]() {
    engine.setWindowSize(640, 360);
    engine.graphics().setMsaa(0);
    engine.graphics().setSsao(false);
    engine.setToggle(Toggle::Shadows, false);
    engine.setToggle(Toggle::Bloom, false);
    engine.graphics().setAmbient(glm::vec3(1.0f), 1.0f);
    look(engine, glm::vec3(0.0f));
    GameEntity plane = engine.create("Plane", Desc("box").at(0, 0, -10).size(12.0f, 7.0f, 0.2f));
    plane.setShader(checkerFile);
    CHECK(engine.getSystemManager().getSystem<ResourceSystem>().findCustomShader(checkerFile)->ok);
    engine.create("Ball", Desc("models/sphere/sphere.obj").at(0, 0, -6).color(0.95f, 0.95f, 0.95f));
  });
  // Native-resolution TAA-off reference
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/ref.bmp"); });
  // Scale 0.5 with FSR (TAA off)
  steps.step(1, [&engine]() {
    engine.graphics().setRenderScale(0.5f);
    engine.graphics().setTaa(false);
    engine.graphics().setFsr(true);
  });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/fsr.bmp"); });
  // Scale 0.5 with TAAU (32 frames to converge)
  steps.step(1, [&engine]() {
    engine.graphics().setFsr(false);
    engine.graphics().setTaa(true);
  });
  steps.step(32, [&engine, dir]() { engine.captureScreenshot(dir + "/taau.bmp"); });
  steps.step(2, [dir]() {
    const Picture ref = readPicture(dir + "/ref.bmp");
    const Picture fsr = readPicture(dir + "/fsr.bmp");
    const Picture taau = readPicture(dir + "/taau.bmp");
    const float fsrMad = meanAbsDiff(fsr, ref);
    const float taauMad = meanAbsDiff(taau, ref);
    std::printf("[taau_is_sharper_than_fsr_at_the_same_scale] MAD vs native: FSR=%.3f, TAAU=%.3f\n", fsrMad, taauMad);
    CHECK(taauMad < fsrMad);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taau_keeps_its_history_when_the_scale_changes) {
  auto resetsBefore = std::make_shared<int>(0);
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.graphics().setRenderScale(0.7f);
    engine.graphics().setTaa(true);
  });
  steps.step(6, [&engine, resetsBefore]() {
    CHECK(renderOf(engine).taaUpscaling());
    *resetsBefore = renderOf(engine).taaHistoryResets();
    renderOf(engine).getRenderer().setDrawScale(0.6f);
  });
  steps.step(4, [&engine, resetsBefore]() {
    CHECK(renderOf(engine).taaUpscaling());
    CHECK_EQ(renderOf(engine).taaHistoryResets(), *resetsBefore);
    renderOf(engine).getRenderer().setDrawScale(0.7f);
  });
  steps.step(4, [&engine, resetsBefore]() {
    CHECK(renderOf(engine).taaUpscaling());
    CHECK_EQ(renderOf(engine).taaHistoryResets(), *resetsBefore);
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taau_leaves_no_trail) {
  auto ball = std::make_shared<GameEntity>();
  const std::string dir = testing::tempDir("taau_trail");
  steps.step(0, [&engine, ball]() {
    *ball = ballScene(engine);
    engine.graphics().setRenderScale(0.5f);
  });
  steps.step(4, []() {});
  for (const bool on : {false, true}) {
    steps.step(1, [&engine, on]() { engine.graphics().setTaa(on); });
    for (int i = 0; i < 20; ++i)
      steps.step(1, [&engine, ball, i, on, dir]() {
        engine.get<Transform>(ball->id()).position = glm::vec3(-2.0f + 0.2f * static_cast<float>(i), 0.0f, -8.0f);
        if (i == 19)
          engine.captureScreenshot(dir + (on ? "/on.bmp" : "/off.bmp"));
      });
    steps.step(2, [&engine, ball]() {
      CHECK_EQ(renderOf(engine).taaMovingModels(), 0);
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
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}

TEST_CASE(taau_with_the_other_options) {
  const std::string dir = testing::tempDir("taau_options");
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.graphics().setRenderScale(0.67f);
    engine.graphics().setTaa(true);
    engine.setToggle(Toggle::Bloom, true);
    engine.graphics().setSsr(true);
    engine.graphics().setSkyColor(glm::vec3(0.05f));
    Skybox &sky = engine.get<Skybox>(engine.find("Sky").id());
    sky.volumetricFog.enabled = true;
    sky.volumetricFog.density = 0.02f;
    sky.ssr.intensity = 1.0f;
  });
  int wait = 2;
  for (const int samples : {2, 4, 0}) {
    steps.step(wait, [&engine, samples]() {
      engine.graphics().setMsaa(samples);
      engine.graphics().setFxaa(samples == 4);
      engine.graphics().setSsao(samples != 0);
      engine.graphics().setFsr(samples == 2);
    });
    wait = 3;
  }
  steps.step(3, [&engine, dir]() {
    CHECK(renderOf(engine).taaUpscaling());
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
    engine.captureScreenshot(dir + "/final.bmp");
  });
  steps.step(2, [dir]() {
    const Picture pic = readPicture(dir + "/final.bmp");
    float brightest = 0.0f;
    for (const glm::vec3 &p : pic.pixels)
      brightest = std::max(brightest, lightOf(p));
    CHECK(brightest > 40.0f); // not black
  });
}

TEST_CASE(taau_in_docked_editor_panel) {
  steps.step(0, [&engine]() {
    ballScene(engine);
    engine.setWindowSize(1000, 600);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.graphics().setRenderScale(0.5f);
    engine.graphics().setTaa(true);
  });
  steps.step(5, [&engine]() {
    auto &rs = renderOf(engine);
    auto &renderer = rs.getRenderer();
    CHECK(rs.taaUpscaling());
    // The Game panel is smaller than the full window, and TAAU history matches the panel's view rect
    CHECK(renderer.getViewWidth() > 0 && renderer.getViewWidth() < renderer.getScreenWidth());
    CHECK_EQ(rs.taaHistorySize().x, renderer.getViewWidth());
    CHECK_EQ(rs.taaHistorySize().y, renderer.getViewHeight());
    CHECK_EQ(int(glGetError()), int(GL_NO_ERROR));
  });
}
