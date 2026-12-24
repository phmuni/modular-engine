// Volumetric fog: the light of the sun and of lamps shows in it, their shadows too; it hides what is far, less high up;
// the player can turn it off; scenes keep it; and nonsense in its settings draws nothing strange.

#include "components/camera.h"
#include "components/light.h"
#include "components/skybox.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <cmath>
#include <limits>
#include <memory>

namespace {
// Nothing but the dark
void darkScene(Engine &engine) {
  engine.setWindowSize(640, 360);
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Bloom, false);
  engine.graphics().setSkyColor(glm::vec3(0.0f));
  engine.graphics().setAmbient(glm::vec3(1.0f), 0.0f);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
  camera.fov = 60.0f;
}

void addLight(Engine &engine, const Light &light, const glm::vec3 &position = glm::vec3(0.0f)) {
  engine.entities().create("Light").withTransform(position, glm::vec3(0.0f)).withLight(light).build();
}

VolumetricFog evenFog(float density) {
  VolumetricFog fog;
  fog.enabled = true;
  fog.density = density;
  fog.falloff = 0.0f;
  fog.anisotropy = 0.0f;
  return fog;
}
} // namespace

TEST_CASE(volumetric_fog_shows_the_sun_and_its_shadows) {
  const std::string dir = testing::tempDir("fog_sun");
  steps.step(0, [&engine]() {
    darkScene(engine);
    // From above, with a roof over the left half
    addLight(engine, Light::directional(glm::vec3(0, -1, 0)));
    engine.create("Roof", Desc("box").at(-50, 8, -20).size(100, 0.5f, 200));
  });
  steps.step(5, [&engine, dir]() { engine.captureScreenshot(dir + "/clear.bmp"); });
  steps.step(2, [&engine]() { engine.graphics().setVolumetricFog(evenFog(0.08f)); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/fog.bmp"); });
  steps.step(2, [&engine]() { engine.graphics().setVolumetricFogQuality(VolumetricFogQuality::Off); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(2, [&engine, dir]() {
    const Picture clear = readPicture(dir + "/clear.bmp"), fog = readPicture(dir + "/fog.bmp"),
                  off = readPicture(dir + "/off.bmp");
    CHECK(clear.brightness(0.85f, 0.6f) < 2.0f);
    CHECK(fog.brightness(0.85f, 0.6f) > 30.0f);                              // in the sun
    CHECK(fog.brightness(0.85f, 0.6f) > fog.brightness(0.15f, 0.6f) * 2.0f); // under the roof
    CHECK(off.pixels == clear.pixels);
    engine.graphics().setVolumetricFogQuality(VolumetricFogQuality::High);
    engine.graphics().setMsaa(0);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/high.bmp"); });
  steps.step(2, [dir]() {
    const Picture high = readPicture(dir + "/high.bmp"), fog = readPicture(dir + "/fog.bmp");
    // Finer, not brighter
    CHECK_NEAR(high.brightness(0.85f, 0.6f), fog.brightness(0.85f, 0.6f), 6.0f);
  });
}

TEST_CASE(volumetric_fog_shows_the_cone_of_a_lamp) {
  const std::string dir = testing::tempDir("fog_lamp");
  steps.step(0, [&engine]() {
    darkScene(engine);
    addLight(engine, Light::spot(glm::vec3(0, -1, 0), glm::vec3(1.0f, 0.2f, 0.2f), 40.0f, 15.0f, 20.0f),
             glm::vec3(0.0f, 3.0f, -10.0f));
    engine.graphics().setVolumetricFog(evenFog(0.05f));
  });
  steps.step(5, [&engine, dir]() { engine.captureScreenshot(dir + "/a.bmp"); });
  steps.step(2, [dir]() {
    const Picture picture = readPicture(dir + "/a.bmp");
    CHECK(picture.brightness(0.5f, 0.4f) > 20.0f);                     // under it
    CHECK(picture.brightness(0.15f, 0.4f) < 5.0f);                     // beside it
    CHECK(picture.brightness(0.5f, 0.02f) < 5.0f);                     // above it
    CHECK(picture.at(0.5f, 0.4f).x > picture.at(0.5f, 0.4f).z * 1.5f); // of its color
  });
}

TEST_CASE(volumetric_fog_shows_the_shadow_of_a_lamp) {
  const std::string dir = testing::tempDir("fog_lamp_shadow");
  steps.step(0, [&engine]() {
    darkScene(engine);
    addLight(engine, Light::point(glm::vec3(1.0f), 40.0f).withShadows(), glm::vec3(0.0f, 3.0f, -10.0f));
    engine.create("Plate", Desc("box").at(0, 1.5f, -10).size(3, 0.2f, 3));
    engine.graphics().setVolumetricFog(evenFog(0.05f));
  });
  steps.step(5, [&engine, dir]() { engine.captureScreenshot(dir + "/shadow.bmp"); });
  steps.step(2, [&engine]() { engine.get<Light>(engine.find("Light").id()).castShadows = false; });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/none.bmp"); });
  steps.step(2, [dir]() {
    const Picture shadow = readPicture(dir + "/shadow.bmp"), none = readPicture(dir + "/none.bmp");
    CHECK(none.brightness(0.5f, 0.6f) > 20.0f);
    CHECK(shadow.brightness(0.5f, 0.6f) < none.brightness(0.5f, 0.6f) * 0.7f);    // under the plate
    CHECK_NEAR(shadow.brightness(0.5f, 0.1f), none.brightness(0.5f, 0.1f), 3.0f); // above the lamp
  });
}

TEST_CASE(volumetric_fog_hides_what_is_far_and_thins_out_above) {
  const std::string dir = testing::tempDir("fog_far");
  auto shot = [&engine, &steps, dir](const std::string &name, const VolumetricFog &fog) {
    steps.step(2, [&engine, fog]() { engine.graphics().setVolumetricFog(fog); });
    steps.step(3, [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp"); });
  };
  steps.step(0, [&engine]() {
    darkScene(engine); // no light at all: the boxes show by a plain ambient, which the fog has none of
    engine.create("Near", Desc("box").at(-4, 0, -12).size(4));
    engine.create("Far", Desc("box").at(16, 0, -48).size(16));
  });
  steps.step(3, []() {});
  VolumetricFog fog = evenFog(0.05f);
  fog.ambient = 0.0f;
  shot("none", VolumetricFog());
  shot("fog", fog);
  fog.height = -5.0f; // all below the camera
  fog.falloff = 5.0f;
  shot("low", fog);
  fog.density = std::nanf("");
  fog.falloff = -std::numeric_limits<float>::infinity();
  shot("nonsense", fog);
  steps.step(2, [dir]() {
    const Picture none = readPicture(dir + "/none.bmp"), thick = readPicture(dir + "/fog.bmp"),
                  low = readPicture(dir + "/low.bmp"), nonsense = readPicture(dir + "/nonsense.bmp");
    const float left = 0.34f, right = 0.66f;
    CHECK(none.brightness(left, 0.5f) > 60.0f);
    CHECK(none.brightness(right, 0.5f) > 60.0f);
    CHECK(thick.brightness(left, 0.5f) < none.brightness(left, 0.5f) * 0.95f);
    CHECK(thick.brightness(right, 0.5f) < thick.brightness(left, 0.5f) * 0.6f);
    CHECK_NEAR(low.brightness(left, 0.5f), none.brightness(left, 0.5f), 2.0f);
    CHECK(nonsense.pixels == none.pixels);
  });
}

TEST_CASE(volumetric_fog_is_kept_with_the_scene) {
  const std::string file = testing::tempDir("fog_scene") + "/fog_scene.json";
  CHECK(!engine.graphics().volumetricFog().enabled);
  CHECK(engine.graphics().volumetricFogQuality() == VolumetricFogQuality::Medium);
  VolumetricFog fog = evenFog(0.07f);
  fog.color = glm::vec3(0.5f, 0.25f, 1.0f);
  fog.height = 3.0f;
  fog.anisotropy = 0.8f;
  fog.distance = 55.0f;
  fog.ambient = 0.4f;
  engine.graphics().setVolumetricFog(fog);
  CHECK(testing::saveWholeScene(engine, file));
  engine.graphics().setVolumetricFog(VolumetricFog());
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    const VolumetricFog loaded = engine.graphics().volumetricFog();
    CHECK(loaded.enabled);
    CHECK_NEAR(loaded.density, 0.07f, 1e-6f);
    CHECK_NEAR(loaded.color.y, 0.25f, 1e-6f);
    CHECK_NEAR(loaded.height, 3.0f, 1e-6f);
    CHECK_NEAR(loaded.falloff, 0.0f, 1e-6f);
    CHECK_NEAR(loaded.anisotropy, 0.8f, 1e-6f);
    CHECK_NEAR(loaded.distance, 55.0f, 1e-6f);
    CHECK_NEAR(loaded.ambient, 0.4f, 1e-6f);
  });
}
