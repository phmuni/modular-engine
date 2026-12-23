// The editor's material previews: a sphere of the material's color on a clear background, drawn again only when the
// material changes, cut-outs cut, glass seen through, and previews not asked for let go.

#include "engine/engine.h"
#include "rendering/resources/material.h"
#include "systems/render/materialPreview.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include "texels.h"
#include <glm/glm.hpp>
#include <vector>

namespace {
ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

uint32_t solidMaterial(Engine &engine, const glm::vec3 &color) {
  ResourceSystem &resources = resourcesOf(engine);
  const uint32_t handle = resources.createMaterial();
  Material &material = resources.getMaterial(handle);
  material.setHasDiffuseTexture(false);
  material.setDiffuseColor(color);
  material.setMetallic(0.0f);
  material.setRoughness(0.6f);
  return handle;
}

// The preview's pixel at (x, y) of 0..1 across, from its bottom left
glm::vec4 pixelOf(gpu::Texture texture, float x, float y) {
  const std::vector<uint8_t> pixels = testing::texelsOf<uint8_t>(texture);
  const int px = static_cast<int>(x * (MaterialPreview::kSize - 1)),
            py = static_cast<int>(y * (MaterialPreview::kSize - 1));
  const size_t at = (static_cast<size_t>(py) * MaterialPreview::kSize + px) * 4;
  return at + 3 < pixels.size() ? glm::vec4(pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3])
                                : glm::vec4(-1.0f);
}
} // namespace

TEST_CASE(material_preview_draws_the_material_on_a_clear_background) {
  MaterialPreview preview;
  const uint32_t red = solidMaterial(engine, glm::vec3(0.8f, 0.1f, 0.1f));
  const uint32_t blue = solidMaterial(engine, glm::vec3(0.1f, 0.2f, 0.9f));
  CHECK(!preview.request(red)); // nothing before it is drawn
  preview.request(blue);

  preview.update(resourcesOf(engine));
  CHECK_EQ(preview.drawCount(), 2);

  const gpu::Texture redTexture = preview.request(red), blueTexture = preview.request(blue);
  CHECK(redTexture && blueTexture && redTexture != blueTexture);
  const glm::vec4 redCenter = pixelOf(redTexture, 0.5f, 0.5f), blueCenter = pixelOf(blueTexture, 0.5f, 0.5f);
  CHECK(redCenter.r > redCenter.b * 2.0f);
  CHECK(blueCenter.b > blueCenter.r * 2.0f);
  CHECK_EQ(int(redCenter.a), 255);
  CHECK_EQ(int(pixelOf(redTexture, 0.02f, 0.02f).a), 0); // the corner is background
  // Lit from above: the top of the sphere is brighter than its bottom
  CHECK(pixelOf(redTexture, 0.5f, 0.75f).r > pixelOf(redTexture, 0.5f, 0.25f).r);
}

TEST_CASE(material_preview_draws_again_only_when_the_material_changes) {
  MaterialPreview preview;
  ResourceSystem &resources = resourcesOf(engine);
  const uint32_t handle = solidMaterial(engine, glm::vec3(0.8f, 0.1f, 0.1f));
  preview.request(handle);
  preview.update(resources);
  CHECK_EQ(preview.drawCount(), 1);
  for (int i = 0; i < 3; ++i) {
    preview.request(handle);
    preview.update(resources);
  }
  CHECK_EQ(preview.drawCount(), 1); // unchanged: not drawn again
  const uint64_t before = MaterialPreview::materialHash(resources, handle);
  resources.getMaterial(handle).setDiffuseColor(glm::vec3(0.1f, 0.9f, 0.1f));
  CHECK(MaterialPreview::materialHash(resources, handle) != before);
  preview.request(handle);
  preview.update(resources);
  CHECK_EQ(preview.drawCount(), 2);
  const glm::vec4 center = pixelOf(preview.request(handle), 0.5f, 0.5f);
  CHECK(center.g > center.r * 2.0f);
  // Not asked for (a request counts for its frame and the next): not drawn, even when changed
  preview.update(resources);
  resources.getMaterial(handle).setDiffuseColor(glm::vec3(0.9f, 0.9f, 0.1f));
  preview.update(resources);
  preview.update(resources);
  CHECK_EQ(preview.drawCount(), 2);
}

// A material let go while its preview was asked for: the preview goes with it, and nothing reads the material
TEST_CASE(material_preview_of_a_material_let_go) {
  MaterialPreview preview;
  ResourceSystem &resources = resourcesOf(engine);
  const uint32_t handle = solidMaterial(engine, glm::vec3(0.5f));
  preview.request(handle);
  preview.update(resources);
  CHECK_EQ(preview.entryCount(), size_t(1));
  preview.request(handle);
  resources.collectUnusedMaterials();
  CHECK(!resources.hasMaterial(handle));
  preview.update(resources);
  CHECK_EQ(preview.entryCount(), size_t(0));
}

TEST_CASE(material_preview_of_glass_is_see_through) {
  MaterialPreview preview;
  ResourceSystem &resources = resourcesOf(engine);
  const uint32_t glass = solidMaterial(engine, glm::vec3(0.5f));
  resources.getMaterial(glass).setAlphaMode(AlphaMode::Blend);
  resources.getMaterial(glass).setBaseColorFactor(glm::vec4(1.0f, 1.0f, 1.0f, 0.4f));
  preview.request(glass);
  preview.update(resources);
  const glm::vec4 center = pixelOf(preview.request(glass), 0.5f, 0.5f);
  CHECK(center.a > 60.0f && center.a < 160.0f); // see-through
}

TEST_CASE(material_preview_cut_out_and_budget_and_forgetting) {
  MaterialPreview preview;
  ResourceSystem &resources = resourcesOf(engine);
  const uint32_t cut = solidMaterial(engine, glm::vec3(0.5f));
  resources.getMaterial(cut).setAlphaMode(AlphaMode::Mask);
  resources.getMaterial(cut).setAlphaCutoff(0.5f);
  resources.getMaterial(cut).setBaseColorFactor(glm::vec4(1.0f, 1.0f, 1.0f, 0.2f)); // under the cutoff: all cut
  preview.request(cut);
  preview.update(resources);
  CHECK_EQ(int(pixelOf(preview.request(cut), 0.5f, 0.5f).a), 0);

  // Four asked for at once: two a frame
  std::vector<uint32_t> many;
  for (int i = 0; i < 4; ++i)
    many.push_back(solidMaterial(engine, glm::vec3(0.2f * i, 0.5f, 0.5f)));
  for (uint32_t handle : many)
    preview.request(handle);
  preview.update(resources, 2);
  CHECK_EQ(preview.drawCount(), 3);
  for (uint32_t handle : many)
    preview.request(handle);
  preview.update(resources, 2);
  CHECK_EQ(preview.drawCount(), 5);

  // Those no longer asked for are let go after a while
  CHECK_EQ(preview.entryCount(), size_t(5));
  for (uint64_t frame = 0; frame <= MaterialPreview::kForgetFrames + 1; ++frame) {
    preview.request(cut);
    preview.update(resources, 0);
  }
  CHECK_EQ(preview.entryCount(), size_t(1));
}
