// Occlusion culling: the CPU depth buffer on its own (front faces, near clipping, shared edges without cracks, coarse
// levels, conservative box tests), what hides what in the renderer (Auto/Always/Never, Occludable, skinned and
// transparent models, immediate recovery when the camera moves), shadows and cubemaps staying whole, the
// dungeon scene looking the same with it on and off, and scene files and player settings keeping the switches.

#include "components/camera.h"
#include "components/cubemap.h"
#include "components/light.h"
#include "components/model.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "engine/playerSettings.h"
#include "rendering/occlusionBuffer.h"
#include "systems/app/cameraSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/saveData.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <memory>
#include <string>
#include <vector>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kSphere = "models/sphere/sphere.obj"; // 3968 triangles (> kMaxAutoOccluderTriangles)
const std::string kWaterShader = "shaders/examples/water.glsl";

RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }
const RenderStats &statsOf(Engine &engine) { return renderOf(engine).getRenderer().getLastFrameStats(); }

void setUpCamera(Engine &engine, const glm::vec3 &from = glm::vec3(0.0f),
                 const glm::vec3 &target = glm::vec3(0.0f, 0.0f, -1.0f), float fov = 60.0f) {
  engine.setWindowSize(640, 360);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(from, target);
  camera.fov = fov;
}

void plainScene(Engine &engine) {
  setUpCamera(engine);
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
}

void fillBoxCorners(const glm::vec3 &low, const glm::vec3 &high, glm::vec3 corners[8]) {
  for (int i = 0; i < 8; ++i)
    corners[i] = glm::vec3(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z);
}

struct Image {
  int width = 0, height = 0;
  std::vector<uint8_t> rgb; // 3 bytes per pixel
};

Image readImage(const std::string &bmpPath) {
  Image image;
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return image;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (!rgba)
    return image;
  image.width = rgba->w;
  image.height = rgba->h;
  image.rgb.resize(static_cast<size_t>(rgba->w) * rgba->h * 3);
  for (int y = 0; y < rgba->h; ++y)
    for (int x = 0; x < rgba->w; ++x) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch + x * 4;
      const size_t out = (static_cast<size_t>(y) * rgba->w + x) * 3;
      image.rgb[out] = p[0];
      image.rgb[out + 1] = p[1];
      image.rgb[out + 2] = p[2];
    }
  SDL_DestroySurface(rgba);
  return image;
}

glm::vec3 pixelAtWorld(Engine &engine, const Image &image, const glm::vec3 &world) {
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  auto &cameras = engine.getSystemManager().getSystem<CameraSystem>();
  const glm::vec4 clip = cameras.getProjectionMatrix(camera) * cameras.getViewMatrix(camera) * glm::vec4(world, 1.0f);
  const glm::vec2 ndc = glm::vec2(clip) / clip.w;
  const int x = std::clamp(static_cast<int>((ndc.x * 0.5f + 0.5f) * image.width), 0, image.width - 1);
  const int y = std::clamp(static_cast<int>((1.0f - (ndc.y * 0.5f + 0.5f)) * image.height), 0, image.height - 1);
  const size_t at = (static_cast<size_t>(y) * image.width + x) * 3;
  return glm::vec3(image.rgb[at], image.rgb[at + 1], image.rgb[at + 2]);
}
} // namespace

TEST_CASE(occlusion_buffer_hides_what_is_behind_and_keeps_what_shows) {
  const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::mat4 perspective = glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 200.0f);
  const glm::mat4 ortho = glm::ortho(-10.0f, 10.0f, -10.0f, 10.0f, 0.1f, 200.0f);

  OcclusionBuffer buffer;
  // Orthographic cameras (shadow cascades) have no occlusion buffer
  CHECK(!buffer.begin(view, ortho, 0.1f));
  CHECK(!buffer.active());

  // Portrait views put the longer side vertically
  const glm::mat4 portrait = glm::perspective(glm::radians(60.0f), 9.0f / 16.0f, 0.1f, 200.0f);
  CHECK(buffer.begin(view, portrait, 0.1f));
  CHECK_EQ(buffer.height(), OcclusionBuffer::kLongSide);
  CHECK_EQ(buffer.width(), 180);

  CHECK(buffer.begin(view, perspective, 0.1f));
  CHECK_EQ(buffer.width(), OcclusionBuffer::kLongSide);
  CHECK_EQ(buffer.height(), 180);
  CHECK_NEAR(buffer.coverage(), 0.0f, 1e-6f);

  // A quad wall at z = -5 facing +Z (two CCW triangles sharing a diagonal from (-3,-2) to (3,2))
  const std::vector<glm::vec3> quadPos = {
      {-3.0f, -2.0f, 0.0f}, {3.0f, -2.0f, 0.0f}, {3.0f, 2.0f, 0.0f}, {-3.0f, 2.0f, 0.0f}};
  const std::vector<uint32_t> frontIndices = {0, 1, 2, 0, 2, 3};
  const std::vector<uint32_t> backIndices = {0, 2, 1, 0, 3, 2};
  const glm::mat4 wallAt5 = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -5.0f));

  // Back faces and mirrored matrices occlude nothing
  CHECK_EQ(buffer.addTriangles(wallAt5, quadPos, backIndices), 0);
  CHECK_EQ(buffer.addTriangles(glm::scale(wallAt5, glm::vec3(-1.0f, 1.0f, 1.0f)), quadPos, frontIndices), 0);
  CHECK_NEAR(buffer.coverage(), 0.0f, 1e-6f);

  // Front faces draw into the buffer
  CHECK_EQ(buffer.addTriangles(wallAt5, quadPos, frontIndices), 2);
  buffer.finish();
  CHECK(buffer.coverage() > 0.15f && buffer.coverage() < 0.9f);

  glm::vec3 corners[8];
  // Small box behind the center (straddling the shared diagonal between the two triangles: no crack between them)
  fillBoxCorners({-0.2f, -0.2f, -9.0f}, {0.2f, 0.2f, -8.0f}, corners);
  CHECK(buffer.isBoxOccluded(corners));

  // Wide box behind the wall (tested at a coarser mip level, still well inside the wall's silhouette)
  fillBoxCorners({-3.5f, -2.2f, -12.0f}, {3.5f, 2.2f, -10.0f}, corners);
  CHECK(buffer.isBoxOccluded(corners));

  // Box in front of the wall: visible
  fillBoxCorners({-0.5f, -0.5f, -3.5f}, {0.5f, 0.5f, -2.5f}, corners);
  CHECK(!buffer.isBoxOccluded(corners));

  // Box peeking past the wall's right edge (x = 3 at z = -5 projects to x = 6 at z = -10): visible
  fillBoxCorners({5.2f, -0.5f, -10.5f}, {6.8f, 0.5f, -9.5f}, corners);
  CHECK(!buffer.isBoxOccluded(corners));

  // Box reaching the near plane / behind the camera: never claimed hidden
  fillBoxCorners({-0.2f, -0.2f, -6.0f}, {0.2f, 0.2f, 0.5f}, corners);
  CHECK(!buffer.isBoxOccluded(corners));

  // Box completely off screen (even with huge coordinates): left to frustum culling, never claimed hidden
  fillBoxCorners({50.0f, -1.0f, -10.0f}, {52.0f, 1.0f, -8.0f}, corners);
  CHECK(!buffer.isBoxOccluded(corners));
  fillBoxCorners({1.0e8f, -1.0f, -10.0f}, {1.0e8f + 10.0f, 1.0f, -8.0f}, corners);
  CHECK(!buffer.isBoxOccluded(corners));

  // A floor straddling the near plane clips cleanly and hides what lies under it
  OcclusionBuffer clipped;
  CHECK(clipped.begin(view, perspective, 0.1f));
  const std::vector<glm::vec3> floorPos = {
      {-200.0f, -1.0f, 50.0f}, {200.0f, -1.0f, 50.0f}, {200.0f, -1.0f, -80.0f}, {-200.0f, -1.0f, -80.0f}};
  CHECK_EQ(clipped.addTriangles(glm::mat4(1.0f), floorPos, frontIndices), 2);
  clipped.finish();
  fillBoxCorners({-1.0f, -5.0f, -15.0f}, {1.0f, -3.0f, -12.0f}, corners);
  CHECK(clipped.isBoxOccluded(corners));

  // Debug image: RGBA, grey over the wall in the middle and dark blue (20, 20, 56) in the uncovered corner
  std::vector<uint8_t> rgba;
  buffer.debugImage(rgba);
  CHECK_EQ(rgba.size(), static_cast<size_t>(buffer.width()) * buffer.height() * 4);
  CHECK_EQ(int(rgba[0]), 20);
  CHECK_EQ(int(rgba[1]), 20);
  CHECK_EQ(int(rgba[2]), 56);
  const size_t mid = (static_cast<size_t>(buffer.height() / 2) * buffer.width() + buffer.width() / 2) * 4;
  CHECK(rgba[mid] == rgba[mid + 1] && rgba[mid] == rgba[mid + 2]);
  CHECK(rgba[mid] > 100);
}

TEST_CASE(occlusion_a_wall_hides_models_behind_it_from_the_camera_passes) {
  auto wall = std::make_shared<GameEntity>();
  auto hiddenBox = std::make_shared<GameEntity>();
  auto hiddenKnight = std::make_shared<GameEntity>();
  auto hiddenGlass = std::make_shared<GameEntity>();
  auto visibleSide = std::make_shared<GameEntity>();
  auto drawnWithOcclusion = std::make_shared<int>(0);

  steps.step(0, [&engine, wall, hiddenBox, hiddenKnight, hiddenGlass, visibleSide]() {
    plainScene(engine);
    *wall = engine.create("Wall", Desc("box").at(0, 0, -4).size(6, 6, 0.4f));
    *hiddenBox = engine.create("HiddenBox", Desc("box").at(-0.8f, 0, -12).size(0.5f));
    *hiddenKnight = engine.create("HiddenKnight", Desc(kKnight).at(0.8f, -0.8f, -12).size(0.8f));
    *hiddenGlass = engine.create("HiddenGlass", Desc("box").at(0, 0.5f, -11).size(0.5f));
    engine.get<Model>(hiddenGlass->id()).opacity = 0.5f;
    // Small and off to the right of the wall: visible, and too small on screen to be an Auto occluder itself
    *visibleSide = engine.create("VisibleSide", Desc("box").at(5.5f, 0, -6).size(0.3f));
  });

  steps.step(3, [&engine, wall, hiddenBox, hiddenKnight, hiddenGlass, visibleSide, drawnWithOcclusion]() {
    const RenderSystem::OcclusionStats &occ = renderOf(engine).occlusionStats();
    CHECK(occ.active);
    CHECK_EQ(occ.occluders, 1);
    CHECK_EQ(occ.culled, 3);
    CHECK_EQ(statsOf(engine).occlusionCulled, 3);
    CHECK(renderOf(engine).isOccluded(hiddenBox->id()));
    CHECK(renderOf(engine).isOccluded(hiddenKnight->id()));
    CHECK(renderOf(engine).isOccluded(hiddenGlass->id()));
    CHECK(!renderOf(engine).isOccluded(wall->id()));
    CHECK(!renderOf(engine).isOccluded(visibleSide->id()));
    *drawnWithOcclusion = statsOf(engine).meshesDrawn;
    engine.graphics().setOcclusionCulling(false);
    CHECK(!engine.graphics().occlusionCulling());
  });

  steps.step(2, [&engine, drawnWithOcclusion]() {
    CHECK(!renderOf(engine).occlusionStats().active);
    CHECK_EQ(statsOf(engine).occlusionCulled, 0);
    // Turning it off draws the hidden box, the hidden glass and all parts of the knight
    CHECK(statsOf(engine).meshesDrawn >= *drawnWithOcclusion + 3);
    engine.graphics().setOcclusionCulling(true);
    // Jumping the camera past the wall reveals what was behind it on the very next frame (no frame of lag)
    setUpCamera(engine, glm::vec3(0.0f, 0.0f, -6.0f), glm::vec3(0.0f, 0.0f, -12.0f));
  });

  steps.step(1, [&engine, hiddenBox, hiddenKnight, hiddenGlass]() {
    CHECK(!renderOf(engine).isOccluded(hiddenBox->id()));
    CHECK(!renderOf(engine).isOccluded(hiddenKnight->id()));
    CHECK(!renderOf(engine).isOccluded(hiddenGlass->id()));
    CHECK_EQ(renderOf(engine).occlusionStats().culled, 0);
  });
}

TEST_CASE(occlusion_modes_auto_always_never_and_occludable) {
  auto front = std::make_shared<GameEntity>();
  auto target = std::make_shared<GameEntity>();

  steps.step(0, [&engine, front, target]() {
    plainScene(engine);
    // A kinematic body (or a model parented under one) is not an occluder in Auto, even when large
    *front = engine.create("Front", Desc("box").at(0, 0, -4).size(10, 8, 0.4f).body(BodyType::Kinematic));
    *target = engine.create("Target", Desc("box").at(0, 0, -12).size(0.5f));
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    // Always makes a moving platform occlude
    engine.get<Model>(front->id()).occluder = OccluderMode::Always;
  });

  steps.step(2, [&engine, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 1);
    CHECK(renderOf(engine).isOccluded(target->id()));
    // Occludable = false keeps the target drawn even behind an occluder
    engine.get<Model>(target->id()).occludable = false;
  });

  steps.step(2, [&engine, front, target]() {
    CHECK(!renderOf(engine).isOccluded(target->id()));
    engine.get<Model>(target->id()).occludable = true;
    // Never stops even a static wall from occluding
    engine.get<RigidBody>(front->id()).type = BodyType::Static;
    engine.get<Model>(front->id()).occluder = OccluderMode::Never;
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    // Transparent models never occlude, even with Always
    engine.get<Model>(front->id()).occluder = OccluderMode::Always;
    engine.get<Model>(front->id()).opacity = 0.5f;
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    // High-triangle meshes (> kMaxAutoOccluderTriangles) skip Auto, but work with Always
    front->destroy();
    *front = engine.create("BigSphere", Desc(kSphere).at(0, 0, -5).size(2.5f));
    target->setPosition({0, 0, -12});
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    engine.get<Model>(front->id()).occluder = OccluderMode::Always;
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 1);
    CHECK(renderOf(engine).isOccluded(target->id()));
    // Custom-shaded models neither occlude (even with Always) nor get occluded
    front->setShader(kWaterShader);
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    // Restore the occluder and put the custom shader on the target behind it: the target is not culled
    front->setShader("");
    target->setShader(kWaterShader);
  });

  steps.step(2, [&engine, front, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 1);
    CHECK(!renderOf(engine).isOccluded(target->id()));
    // A child model under a kinematic parent is also treated as moving in Auto
    front->destroy();
    GameEntity mover = engine.create("Mover", Desc().at(0, 0, -4).body(BodyType::Kinematic));
    *front = engine.create("ChildWall", Desc("box").at(0, 0, -4).size(10, 8, 0.4f));
    front->setParent(mover);
    target->setShader("");
  });

  steps.step(2, [&engine, target]() {
    CHECK_EQ(renderOf(engine).occlusionStats().occluders, 0);
    CHECK(!renderOf(engine).isOccluded(target->id()));
  });
}

TEST_CASE(occlusion_hidden_models_still_cast_shadows_and_appear_in_probes) {
  const std::string dir = testing::tempDir("occlusion_shadows");
  auto wall = std::make_shared<GameEntity>();
  auto caster = std::make_shared<GameEntity>();
  auto probeEntity = std::make_shared<GameEntity>();
  auto shotOn = std::make_shared<Image>(), shotOff = std::make_shared<Image>();
  auto shadowTrianglesOn = std::make_shared<int>(0);

  steps.step(0, [&engine, wall, caster, probeEntity]() {
    setUpCamera(engine, glm::vec3(0.0f, 2.0f, 8.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    engine.graphics().setSsao(false);
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.graphics().setAmbient(glm::vec3(0.0f), 0.0f);
    // Straight down turned 45 degrees about Z: light travels along (+sin 45, -cos 45, 0), casting shadows toward +X
    engine.entities()
        .create("Sun")
        .withTransform(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 45.0f))
        .withLight(Light::directional(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 2.5f))
        .build();
    // Floor visible to the right of the wall, where the hidden pillar's shadow lands around (+0.9, 0, 0)
    engine.create("Floor", Desc("box").at(0.0f, -0.2f, 0.0f).size(30.0f, 0.4f, 30.0f).color(0.85f, 0.85f, 0.85f));
    // Wall in front of the left side (z = 3), completely hiding the pillar behind it at (-2.2, 1.5, 0)
    *wall = engine.create("Wall", Desc("box").at(-2.0f, 2.0f, 3.0f).size(4.5f, 5.0f, 0.4f).color(0.5f, 0.5f, 0.5f));
    *caster =
        engine.create("HiddenPillar", Desc("box").at(-2.2f, 1.5f, 0.0f).size(1.2f, 3.0f, 2.5f).color(0.9f, 0.2f, 0.2f));

    // A cubemap tucked behind the wall (away from the tested floor spot)
    Entity probeId = engine.entities()
                         .create("BackProbe")
                         .withTransform(glm::vec3(-2.2f, 1.5f, -3.0f))
                         .withComponent<Cubemap>()
                         .build();
    Cubemap &probe = engine.get<Cubemap>(probeId);
    probe.size = glm::vec3(4.0f);
    probe.resolution = 64;
    *probeEntity = engine.entity(probeId);
  });

  steps.step(2, [&engine]() { renderOf(engine).resetCaches(); }); // nothing moves: they would not be drawn again
  steps.step(1, [&engine, dir, caster, probeEntity, shadowTrianglesOn]() {
    CHECK(renderOf(engine).isOccluded(caster->id()));
    *shadowTrianglesOn = renderOf(engine).getShadowTriangles();
    CHECK(*shadowTrianglesOn > 0);
    // Refreshing the probe behind the wall still draws everything into the probe, then keeps the camera's occlusion
    CHECK(probeEntity->refreshCubemap());
    engine.captureScreenshot(dir + "/on.bmp", 0.0f, false);
  });

  steps.step(2, [&engine, dir, caster, shotOn]() {
    *shotOn = readImage(dir + "/on.bmp");
    CHECK(renderOf(engine).isOccluded(caster->id()));
    engine.graphics().setOcclusionCulling(false);
  });

  steps.step(1, [&engine]() { renderOf(engine).resetCaches(); });
  steps.step(1, [&engine, dir, shadowTrianglesOn]() {
    CHECK_EQ(renderOf(engine).getShadowTriangles(), *shadowTrianglesOn);
    engine.captureScreenshot(dir + "/off.bmp", 0.0f, false);
  });

  steps.step(2, [&engine, dir, shotOn, shotOff]() {
    *shotOff = readImage(dir + "/off.bmp");
    // On the floor at (+0.9, 0, 0) the hidden pillar blocks the sun; at (+0.9, 0, -2.5) neither wall nor pillar does
    const glm::vec3 shadowedOn = pixelAtWorld(engine, *shotOn, glm::vec3(0.9f, 0.0f, 0.0f));
    const glm::vec3 shadowedOff = pixelAtWorld(engine, *shotOff, glm::vec3(0.9f, 0.0f, 0.0f));
    const glm::vec3 litOn = pixelAtWorld(engine, *shotOn, glm::vec3(0.9f, 0.0f, -2.5f));
    CHECK(litOn.x + litOn.y + litOn.z > 100.0f);
    CHECK(shadowedOn.x + shadowedOn.y + shadowedOn.z < (litOn.x + litOn.y + litOn.z) * 0.1f);
    CHECK_NEAR(shadowedOn.x, shadowedOff.x, 2.0f);
    CHECK_NEAR(shadowedOn.y, shadowedOff.y, 2.0f);
    CHECK_NEAR(shadowedOn.z, shadowedOff.z, 2.0f);
  });
}

TEST_CASE(occlusion_picture_is_the_same_on_and_off_in_the_dungeon) {
  const std::string dir = testing::tempDir("occlusion_dungeon");
  auto shotOn = std::make_shared<Image>(), shotOff = std::make_shared<Image>();
  auto trianglesOn = std::make_shared<int>(0), culledOn = std::make_shared<int>(0);

  engine.setWindowSize(640, 360);
  engine.loadScene(EngineConfig::resolveAsset("scenes/dungeon.json"));
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "dungeon.json to load", 300);

  steps.step(3, [&engine, dir, culledOn, trianglesOn]() {
    const RenderSystem::OcclusionStats &occ = renderOf(engine).occlusionStats();
    CHECK(occ.active);
    CHECK(occ.occluders >= 10);
    CHECK(occ.culled >= 100);
    *culledOn = occ.culled;
    *trianglesOn = statsOf(engine).triangles;
    engine.captureScreenshot(dir + "/on.bmp", 0.0f, false);
  });

  steps.step(2, [&engine, dir, shotOn]() {
    *shotOn = readImage(dir + "/on.bmp");
    // Exercising the debug view makes a texture of the buffer's size and cleans up when turned off
    engine.editing().setOcclusionDebugView(true);
    CHECK(engine.editing().occlusionDebugView());
  });

  steps.step(2, [&engine]() {
    CHECK(renderOf(engine).occlusionDebugTexture());
    CHECK_EQ(renderOf(engine).occlusionDebugSize().x, OcclusionBuffer::kLongSide);
    engine.editing().setOcclusionDebugView(false);
    engine.graphics().setOcclusionCulling(false);
  });

  steps.step(2, [&engine, dir, trianglesOn]() {
    CHECK_EQ(statsOf(engine).occlusionCulled, 0);
    CHECK(statsOf(engine).triangles > *trianglesOn + 40000);
    engine.captureScreenshot(dir + "/off.bmp", 0.0f, false);
  });

  steps.step(2, [&engine, dir, shotOn, shotOff, culledOn, trianglesOn]() {
    *shotOff = readImage(dir + "/off.bmp");
    CHECK_EQ(shotOn->width, shotOff->width);
    CHECK_EQ(shotOn->height, shotOff->height);
    CHECK(shotOn->width > 0 && shotOn->height > 0);
    int changedPixels = 0;
    int maxDiff = 0;
    for (size_t i = 0; i + 2 < shotOn->rgb.size(); i += 3) {
      const int dr = std::abs(int(shotOn->rgb[i]) - int(shotOff->rgb[i]));
      const int dg = std::abs(int(shotOn->rgb[i + 1]) - int(shotOff->rgb[i + 1]));
      const int db = std::abs(int(shotOn->rgb[i + 2]) - int(shotOff->rgb[i + 2]));
      const int worst = std::max({dr, dg, db});
      maxDiff = std::max(maxDiff, worst);
      if (worst > 4)
        ++changedPixels;
    }
    printf("[occlusion] dungeon: %d hidden, %d vs %d triangles, max channel diff %d, pixels >4 diff %d\n", *culledOn,
           *trianglesOn, statsOf(engine).triangles, maxDiff, changedPixels);
    CHECK_EQ(changedPixels, 0);
  });
}

TEST_CASE(occlusion_modes_are_saved_in_scenes_only_when_changed_and_setting_works) {
  const std::string file = testing::tempDir("occlusion_scene") + "/occlusion_scene.json";
  engine.create("Default", Desc("box").at(0, 0, -3));
  GameEntity always = engine.create("Always", Desc("box").at(2, 0, -3));
  engine.get<Model>(always.id()).occluder = OccluderMode::Always;
  GameEntity never = engine.create("Never", Desc("box").at(4, 0, -3));
  engine.get<Model>(never.id()).occluder = OccluderMode::Never;
  GameEntity unoccludable = engine.create("Unoccludable", Desc("box").at(6, 0, -3));
  engine.get<Model>(unoccludable.id()).occludable = false;

  CHECK(testing::saveWholeScene(engine, file));

  std::ifstream in(file);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  auto countOf = [&](const std::string &needle) {
    int count = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1))
      ++count;
    return count;
  };
  CHECK_EQ(countOf("\"occluder\""), 2);
  CHECK_EQ(countOf("\"occludable\""), 1);

  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    const Model &def = engine.get<Model>(engine.find("Default").id());
    CHECK(def.occluder == OccluderMode::Auto);
    CHECK(def.occludable);
    CHECK(engine.get<Model>(engine.find("Always").id()).occluder == OccluderMode::Always);
    CHECK(engine.get<Model>(engine.find("Never").id()).occluder == OccluderMode::Never);
    CHECK(!engine.get<Model>(engine.find("Unoccludable").id()).occludable);

    // Player setting
    CHECK(engine.graphics().occlusionCulling());
    CHECK(std::get<bool>(engine.settings().get("occlusionCulling")));
    CHECK(engine.settings().set("occlusionCulling", false));
    CHECK(!engine.graphics().occlusionCulling());
    CHECK(!std::get<bool>(engine.settings().get("occlusionCulling")));
    CHECK_EQ(engine.settings().label("occlusionCulling"), std::string("Off"));
    engine.settings().reset("occlusionCulling");
    CHECK(engine.graphics().occlusionCulling());
  });
}
