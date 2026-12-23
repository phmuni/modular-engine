// Height maps (parallax occlusion mapping): a material's height texture makes its surface look sunk in, moving what it
// shows away from the eye by how deep it is; white (the surface itself) or a scale of 0 leaves it where it was. Also
// what material files and scenes keep of it, and texture sets filling it.

#include "components/camera.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/material.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>

namespace {
std::string tempFile(const std::string &name) {
  static const std::string folder = testing::tempDir("parallax");
  return folder + "/" + name;
}

void writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}

// A 64x64 picture: `inside` for u from `from` to `to` (in 64ths), `outside` elsewhere
std::string band(const std::string &name, int from, int to, uint8_t inside, uint8_t outside) {
  const std::string path = tempFile(name);
  SDL_Surface *surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGB24);
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x) {
      uint8_t *p = static_cast<uint8_t *>(surface->pixels) + y * surface->pitch + x * 3;
      p[0] = p[1] = p[2] = x >= from && x < to ? inside : outside;
    }
  SDL_SaveBMP(surface, path.c_str());
  SDL_DestroySurface(surface);
  return path;
}

// A 2x2 square facing +Z with texture coordinates 0..1 across it
std::string square() {
  const std::string path = tempFile("square.obj");
  writeFile(path, "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nv -1 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
                  "f 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n");
  return path;
}

// The first column, from the left along the middle row, brighter than half: where the black turns white
int edgeColumn(const std::string &path) {
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + path);
    return -1;
  }
  int found = -1;
  const int row = rgba->h / 2;
  for (int x = 0; x < rgba->w && found < 0; ++x) {
    const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + row * rgba->pitch + x * 4;
    if (p[0] > 128)
      found = x;
  }
  const int width = rgba->w;
  SDL_DestroySurface(rgba);
  return found < 0 ? -1 : found * 1000 / width; // in thousandths of the width, whatever the window's size
}

const Material &materialOf(Engine &engine, Entity entity) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  return resources.getMaterial(engine.get<Model>(entity).materialHandles.at(0));
}
} // namespace

// Seen from the +U side, a surface sunk all over (a black height map) shows texels from further toward -U: the black
// reaches further across. White (no depth) and a scale of 0 leave the edge where the plain texture has it. The white
// band stops short of the right side, so what the repeat brings in at the left side is black too.
TEST_CASE(parallax_height_map_sinks_the_surface_away_from_the_eye) {
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(glm::vec3(2.5f, 0.0f, 3.0f), glm::vec3(0.0f));
  camera.fov = 60.0f;

  GameEntity plane = engine.create("Plane", Desc(square()));
  plane.setTexture("diffuse", band("diffuse.bmp", 32, 56, 255, 0));
  plane.setUnlit(true);              // the texture's own colors, so the edge is sharp
  band("deep.bmp", 0, 64, 0, 0);     // sunk all over
  band("flat.bmp", 0, 64, 255, 255); // the surface itself all over

  auto edges = std::make_shared<std::vector<int>>();
  const std::string shot = tempFile("shot.bmp");
  auto capture = [&engine, &steps, shot](int frames) {
    steps.step(frames, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  };
  auto measure = [&steps, edges, shot](int frames, std::function<void()> next) {
    steps.step(frames, [edges, shot, next] {
      edges->push_back(edgeColumn(shot));
      next();
    });
  };

  capture(6);
  measure(2, [plane]() mutable {
    plane.setTexture("height", tempFile("deep.bmp"));
    plane.setHeightScale(0.1f);
  });
  capture(4);
  measure(2, [plane]() mutable { plane.setHeightScale(0.0f); });
  capture(4);
  measure(2, [plane]() mutable {
    plane.setHeightScale(0.1f);
    plane.setTexture("height", tempFile("flat.bmp"));
  });
  capture(4);
  measure(2, [] {});
  steps.step(1, [&engine, edges, plane] {
    CHECK_EQ(edges->size(), size_t(4));
    if (edges->size() != 4)
      return;
    const int plain = (*edges)[0], deep = (*edges)[1], off = (*edges)[2], flat = (*edges)[3];
    std::printf("edge at %d, sunk %d, scale 0 %d, white %d (thousandths of the width)\n", plain, deep, off, flat);
    CHECK(plain > 400 && plain < 600); // the middle of the square, in the middle of the picture
    // 0.1 deep seen at about 40 degrees from the normal: 0.083 of the texture, 0.17 of the 2-wide square, which is
    // about 0.016 of the picture's width at that distance
    CHECK(deep > plain + 8);
    CHECK(deep < plain + 30);
    CHECK(std::abs(off - plain) <= 1);
    CHECK(std::abs(flat - plain) <= 1);
    CHECK_NEAR(materialOf(engine, plane.id()).getHeightScale(), 0.1f, 1e-6f);
  });
}

// The height texture and its scale go to the material file and back; a scene keeps an entity's own scale on top of
// the file's; setHeightScale clamps and refuses NaN; texture sets fill the slot from a "_height" file
TEST_CASE(parallax_height_map_in_material_files_and_scenes) {
  const std::string height = band("rough.bmp", 0, 32, 0, 255);
  const std::string file = tempFile("stone.mat.json");
  writeFile(file, R"({"textures":{"height":")" + height + R"("},"heightScale":0.05})");
  GameEntity a = engine.create("A", Desc(square()));
  CHECK(a.setMaterial(file));
  const Material &m = materialOf(engine, a.id());
  CHECK(m.getHeight() != 0);
  CHECK_NEAR(m.getHeightScale(), 0.05f, 1e-6f);

  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const std::string copy = tempFile("copy.mat.json");
  CHECK(resources.saveMaterialFile(engine.get<Model>(a.id()).materialHandles[0], copy));
  std::ifstream in(copy);
  const nlohmann::json written = nlohmann::json::parse(in);
  CHECK(written["textures"].contains("height"));
  CHECK_NEAR(written["heightScale"].get<float>(), 0.05f, 1e-6f);
  GameEntity b = engine.create("B", Desc(square()));
  CHECK(b.setMaterial(copy));
  CHECK_EQ(materialOf(engine, b.id()).getHeight(), m.getHeight());
  CHECK_NEAR(materialOf(engine, b.id()).getHeightScale(), 0.05f, 1e-6f);

  // Changing the scale on one user of the file gives it a copy: the other user keeps the file's
  GameEntity c = engine.create("C", Desc(square()));
  CHECK(c.setMaterial(copy));
  CHECK_EQ(engine.get<Model>(c.id()).materialHandles[0], engine.get<Model>(b.id()).materialHandles[0]);
  c.setHeightScale(0.15f);
  CHECK_NEAR(materialOf(engine, c.id()).getHeightScale(), 0.15f, 1e-6f);
  CHECK_NEAR(materialOf(engine, b.id()).getHeightScale(), 0.05f, 1e-6f);
  CHECK(engine.get<Model>(c.id()).materialHandles[0] != engine.get<Model>(b.id()).materialHandles[0]);
  CHECK_EQ(materialOf(engine, c.id()).getHeight(), materialOf(engine, b.id()).getHeight()); // the copy keeps the map
  c.destroy();

  // A plain material has no height map and the default scale
  GameEntity plain = engine.create("Plain", Desc(square()));
  CHECK_EQ(materialOf(engine, plain.id()).getHeight(), GLuint(0));
  CHECK_NEAR(materialOf(engine, plain.id()).getHeightScale(), Material::kDefaultHeightScale, 1e-6f);
  plain.setHeightScale(5.0f);
  CHECK_NEAR(materialOf(engine, plain.id()).getHeightScale(), Material::kMaxHeightScale, 1e-6f);
  plain.setHeightScale(-1.0f);
  CHECK_NEAR(materialOf(engine, plain.id()).getHeightScale(), 0.0f, 1e-6f);
  plain.setHeightScale(std::nanf(""));
  CHECK_NEAR(materialOf(engine, plain.id()).getHeightScale(), Material::kDefaultHeightScale, 1e-6f);
  plain.destroy();

  // The scene keeps the file and the entity's own scale on top of it, and a height texture set on a plain part
  a.setHeightScale(0.08f);
  GameEntity textured = engine.create("Textured", Desc(square()).at(3, 0, 0));
  textured.setTexture("height", height);
  const std::string scene = tempFile("scene.json");
  CHECK(testing::saveWholeScene(engine, scene));
  a.destroy();
  b.destroy();
  textured.destroy();
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    GameEntity a = engine.find("A");
    GameEntity textured = engine.find("Textured");
    CHECK(a.valid() && textured.valid());
    if (!a.valid() || !textured.valid())
      return;
    CHECK(materialOf(engine, a.id()).getHeight() != 0);
    CHECK_NEAR(materialOf(engine, a.id()).getHeightScale(), 0.08f, 1e-6f);
    CHECK(materialOf(engine, textured.id()).getHeight() != 0);
    CHECK_NEAR(materialOf(engine, textured.id()).getHeightScale(), Material::kDefaultHeightScale, 1e-6f);
    // Removing it leaves no height map
    engine.getSystemManager().getSystem<ResourceSystem>().removeTexture(textured.id(), 0, TextureSlot::Height);
    CHECK_EQ(materialOf(engine, textured.id()).getHeight(), GLuint(0));
  });
}
