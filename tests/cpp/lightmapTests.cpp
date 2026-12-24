// Baked lighting: lightmaps, the baked light mode and the shadow masks. A closed room with a lamp and a pillar: what
// its floor looks like with the lamp in real time and baked, what becomes of it when something changes, the mesh's
// lightmap coordinates, and the files.

#include "components/hidden.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/lightBaker.h"
#include "rendering/resources/mesh.h"
#include "systems/render/lightSystem.h"
#include "systems/render/lightmaps.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace {
RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }
Lightmaps &mapsOf(Engine &engine) { return renderOf(engine).lightmaps(); }

// A screenshot's pixels, 0-255
struct Picture {
  int width = 0, height = 0;
  std::vector<glm::vec3> pixels;
  // Around a spot given as shares of the width and height, averaged
  glm::vec3 at(float x, float y) const {
    if (pixels.empty())
      return glm::vec3(-1.0f);
    glm::vec3 sum(0.0f);
    const int cx = static_cast<int>(x * width), cy = static_cast<int>(y * height);
    for (int dy = -2; dy <= 2; ++dy)
      for (int dx = -2; dx <= 2; ++dx)
        sum +=
            pixels[static_cast<size_t>(std::clamp(cy + dy, 0, height - 1)) * width + std::clamp(cx + dx, 0, width - 1)];
    return sum / 25.0f;
  }
};
Picture readPicture(const std::string &path) {
  Picture picture;
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + path);
    return picture;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (!rgba)
    return picture;
  picture.width = rgba->w;
  picture.height = rgba->h;
  for (int y = 0; y < rgba->h; ++y)
    for (int x = 0; x < rgba->w; ++x) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch + x * 4;
      picture.pixels.emplace_back(p[0], p[1], p[2]);
    }
  SDL_DestroySurface(rgba);
  return picture;
}
float sum(const glm::vec3 &c) { return c.x + c.y + c.z; }

using Shots = std::shared_ptr<std::vector<Picture>>;
void shoot(Engine &engine, testing::Steps &steps, const std::string &dir, const std::string &name, const Shots &shots) {
  steps.step(3, [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp", 0.0f, false); });
  steps.step(2, [dir, name, shots]() { shots->push_back(readPicture(dir + "/" + name + ".bmp")); });
}

GameEntity box(Engine &engine, const char *name, const glm::vec3 &at, const glm::vec3 &size, const glm::vec3 &color,
               bool isStatic = true) {
  GameEntity made = engine.create(
      name, Desc("box").at(at.x, at.y, at.z).size(size.x, size.y, size.z).color(color.x, color.y, color.z));
  engine.get<Model>(made.id()).staticMode = isStatic ? StaticMode::Yes : StaticMode::No;
  return made;
}

// A white floor and back wall before the test camera (0, 2, 8), and a lamp over them
Entity makeCorner(Engine &engine, LightMode mode, bool shadows = false) {
  box(engine, "Floor", {0, -0.2f, 0}, {20, 0.4f, 20}, glm::vec3(0.8f));
  box(engine, "Wall", {0, 4, -6}, {20, 8, 0.4f}, glm::vec3(0.8f));
  Light lamp = Light::point(glm::vec3(1.0f, 0.9f, 0.8f), 1.5f);
  lamp.range = 60.0f;
  lamp.mode = mode;
  lamp.castShadows = shadows;
  lamp.shadowRange = 40.0f;
  return engine.entities().create("Lamp").withTransform(glm::vec3(0.0f, 5.0f, 0.0f)).withLight(lamp).build();
}
Entity makeLightmap(Engine &engine, const std::string &file, float texelsPerUnit = 4.0f) {
  Entity entity = engine.entities().create("Lightmap").withComponent<Lightmap>().build();
  Lightmap &lightmap = engine.get<Lightmap>(entity);
  lightmap.texelsPerUnit = texelsPerUnit;
  lightmap.samples = 64;
  lightmap.bakedPath = file; // an absolute path: where to write
  return entity;
}
} // namespace

// Baked whole, a light looks as it did in real time, and then costs nothing
TEST_CASE(lightmap_baked_light_looks_like_the_real_time_one) {
  const std::string dir = testing::tempDir("lightmap_baked");
  const Shots shots = std::make_shared<std::vector<Picture>>();
  steps.step(0, [&engine, dir]() {
    makeCorner(engine, LightMode::Baked);
    const Entity map = makeLightmap(engine, dir + "/room.lightmap");
    engine.get<Lightmap>(map).bounces = 1; // just the sky and the first bounce: near the real-time picture
  });
  shoot(engine, steps, dir, "before", shots); // 0: not baked yet, it shines in real time
  steps.step(0, [&engine]() {
    CHECK_EQ(mapsOf(engine).surfaceCount(), 0);
    CHECK_EQ(engine.bakeLighting(), 1);
  });
  shoot(engine, steps, dir, "baked", shots); // 1
  steps.step(0, [&engine]() {
    CHECK_EQ(mapsOf(engine).surfaceCount(), 2);
    auto &lights = engine.getSystemManager().getSystem<LightSystem>();
    CHECK_EQ(lights.visibleLightCount(), 0);
    // Changed to real time, it shines again (over the lightmap, until the next bake)
    engine.get<Light>(engine.find("Lamp").id()).mode = LightMode::Realtime;
  });
  steps.step(2, [&engine]() {
    CHECK_EQ(engine.getSystemManager().getSystem<LightSystem>().visibleLightCount(), 1);
    engine.get<Light>(engine.find("Lamp").id()).mode = LightMode::Baked;
    // A wall that is moved is lit without its lightmap
    engine.get<Transform>(engine.find("Wall").id()).position.z -= 1.0f;
  });
  steps.step(2, [&engine]() {
    CHECK_EQ(mapsOf(engine).surfaceCount(), 1);
    engine.get<Transform>(engine.find("Wall").id()).position.z += 1.0f;
  });
  steps.step(2, [&engine]() {
    CHECK_EQ(mapsOf(engine).surfaceCount(), 2);
    CHECK_EQ(engine.clearLighting(), 1);
  });
  shoot(engine, steps, dir, "cleared", shots); // 2
  steps.step(0, [shots]() {
    CHECK_EQ(shots->size(), size_t(3));
    if (shots->size() < 3)
      return;
    for (const glm::vec2 spot :
         {glm::vec2(0.5f, 0.7f), glm::vec2(0.3f, 0.8f), glm::vec2(0.5f, 0.3f), glm::vec2(0.7f, 0.4f)}) {
      const glm::vec3 live = (*shots)[0].at(spot.x, spot.y), baked = (*shots)[1].at(spot.x, spot.y);
      printf("[lightmap] at %.1f %.1f real time %.0f %.0f %.0f, baked %.0f %.0f %.0f\n", spot.x, spot.y, live.x, live.y,
             live.z, baked.x, baked.y, baked.z);
      CHECK(sum(live) > 60.0f);
      CHECK(sum(baked) > sum(live) * 0.85f); // the bounce is extra
      CHECK(sum(baked) < sum(live) * 1.5f);
      CHECK(testing::isNear((*shots)[2].at(spot.x, spot.y), live, 2.0f));
    }
  });
}

// A pillar's shadow: baked whole, and in a mixed light's mask when the light gets no real-time shadow
TEST_CASE(lightmap_shadows_baked_and_masked) {
  const std::string dir = testing::tempDir("lightmap_shadows");
  const Shots shots = std::make_shared<std::vector<Picture>>();
  steps.step(0, [&engine, dir]() {
    const Entity lamp = makeCorner(engine, LightMode::Mixed, true);
    engine.get<Transform>(lamp).position = glm::vec3(-5.0f, 4.0f, 0.0f);
    box(engine, "Pillar", {-2, 1.5f, 0}, {0.8f, 3, 3}, glm::vec3(0.8f));
    makeLightmap(engine, dir + "/room.lightmap", 6.0f);
    CHECK_EQ(engine.bakeLighting(), 1);
    const LightmapData *data = mapsOf(engine).data(engine.find("Lightmap").id());
    CHECK(data != nullptr);
    if (data) {
      CHECK_EQ(data->lights.size(), size_t(1));
      CHECK_EQ(data->lights[0].channel, 0);
      CHECK(!data->lights[0].baked);
      CHECK_EQ(data->layersPerPage, 2);
    }
  });
  shoot(engine, steps, dir, "realtime", shots); // 0: the lamp's own shadow
  steps.step(0, [&engine]() {
    // Its real-time shadow ends before the floor: what is left is the mask's
    engine.get<Light>(engine.find("Lamp").id()).shadowRange = 0.5f;
  });
  shoot(engine, steps, dir, "mask", shots);                                 // 1
  steps.step(0, [&engine]() { engine.setToggle(Toggle::Shadows, false); }); // the mask is all there is
  shoot(engine, steps, dir, "maskAlone", shots);                            // 2
  steps.step(0, [&engine]() {
    engine.setToggle(Toggle::Shadows, true);
    engine.get<Light>(engine.find("Lamp").id()).mode = LightMode::Realtime; // no mask, no shadow
  });
  shoot(engine, steps, dir, "none", shots); // 3
  steps.step(0, [&engine]() {
    engine.get<Light>(engine.find("Lamp").id()).mode = LightMode::Baked;
    CHECK_EQ(engine.bakeLighting(), 1);
  });
  shoot(engine, steps, dir, "baked", shots); // 4
  steps.step(0, [shots]() {
    CHECK_EQ(shots->size(), size_t(5));
    if (shots->size() < 5)
      return;
    const glm::vec2 spot(0.72f, 0.72f); // on the floor, behind the pillar from the lamp
    float s[5];
    for (int i = 0; i < 5; ++i)
      s[i] = sum((*shots)[i].at(spot.x, spot.y));
    printf("[lightmap shadows] real time %.0f, mask %.0f and alone %.0f, none %.0f, baked %.0f\n", s[0], s[1], s[2],
           s[3], s[4]);
    CHECK(s[3] > s[0] + 40.0f);
    CHECK_NEAR(s[1], s[0], 15.0f);
    CHECK_NEAR(s[2], s[0], 15.0f);
    CHECK_NEAR(s[4], s[0], 25.0f);
  });
}

// What moves takes a baked light's light from the light probes
TEST_CASE(light_probes_hold_the_baked_lights_direct_light) {
  const std::string dir = testing::tempDir("lightmap_probes");
  steps.step(0, [&engine, dir]() {
    const Entity lamp = makeCorner(engine, LightMode::Mixed);
    makeLightmap(engine, dir + "/room.lightmap", 1.0f);
    Entity volume = engine.entities()
                        .create("Volume")
                        .withTransform(glm::vec3(0.0f, 3.0f, 0.0f))
                        .withComponent<LightProbeVolume>()
                        .build();
    LightProbeVolume &component = engine.get<LightProbeVolume>(volume);
    component.size = glm::vec3(8.0f, 4.0f, 8.0f);
    component.spacing = 4.0f;
    component.bakedPath = dir + "/room.lightprobes";
    auto light = [&]() {
      const LightProbeData *data = renderOf(engine).lightProbes().data(volume);
      float total = 0.0f;
      for (size_t i = 0; data && i < data->points.size(); ++i)
        total += sum(data->points[i][0]);
      return total;
    };
    CHECK_EQ(engine.bakeLighting(), 2);
    const float bounce = light();
    engine.get<Light>(lamp).mode = LightMode::Baked;
    CHECK(engine.isLightingStale(volume));
    CHECK_EQ(engine.bakeLighting(), 2);
    const float whole = light();
    // Without a lightmap a baked light stays a real-time one, so the probes must not have it
    engine.entity(engine.find("Lightmap").id()).destroy();
    CHECK_EQ(engine.bakeLighting(), 1);
    const float without = light();
    printf("[lightmap probes] mixed %.2f, baked %.2f, baked with no lightmap %.2f\n", bounce, whole, without);
    CHECK(bounce > 0.0f);
    CHECK(whole > bounce * 1.5f);
    CHECK_NEAR(without, bounce, bounce * 0.05f);
  });
}

// A lamp's bulb does not put out its own light, and a wall does not let any through
TEST_CASE(light_baker_bulbs_and_walls) {
  steps.step(0, []() {
    LightBakeScene scene;
    scene.materials.push_back({glm::vec3(0.8f), glm::vec3(0.0f), true});
    scene.materials.push_back({glm::vec3(0.8f), glm::vec3(1.0f), true});
    auto quad = [&](const glm::vec3 &center, const glm::vec3 &x, const glm::vec3 &y, uint32_t material, int owner) {
      const glm::vec3 n = glm::normalize(glm::cross(x, y));
      const glm::vec3 a = center - x - y, b = center + x - y, c = center + x + y, d = center - x + y;
      scene.triangles.push_back({{a, b, c}, {n, n, n}, material, owner});
      scene.triangles.push_back({{a, c, d}, {n, n, n}, material, owner});
    };
    LightBakeScene::Light lamp;
    lamp.position = glm::vec3(0.0f, 5.0f, 0.0f);
    lamp.range = 50.0f;
    lamp.baked = true;
    lamp.owner = 7;
    scene.lights.push_back(lamp);
    auto below = [&]() { // the direct light at points under the lamp
      LightBaker baker(scene, {16, 1}, {},
                       {{glm::ivec3(2), glm::vec3(-0.5f, 0.5f, -0.5f), glm::vec3(0.5f, 1.0f, 0.5f)}});
      baker.wait();
      float total = 0.0f;
      for (const LightProbeData::Point &point : baker.points(0))
        total += sum(point[0]);
      return total;
    };
    const LightBakeScene empty = scene;
    const float open = below();
    quad({0, 4.5f, 0}, {0.3f, 0, 0}, {0, 0, 0.3f}, 0, 7); // its own lamp
    const float own = below();
    scene = empty;
    quad({0, 4.5f, 0}, {3, 0, 0}, {0, 0, 3}, 0, 3); // a board in the way
    const float board = below();
    scene = empty;
    quad({0, 4.5f, 0}, {3, 0, 0}, {0, 0, 3}, 1, 3); // one that shines
    const float shining = below();
    printf("[light baker] open %.3f, own lamp %.3f, board %.3f, shining %.3f\n", open, own, board, shining);
    CHECK(open > 0.1f);
    CHECK_NEAR(own, open, open * 0.1f);
    CHECK(board < open * 0.05f);
    CHECK(shining > open * 0.9f);
  });
}

// The lightmap coordinates: every triangle stays itself, inside the square, and none lies over another
TEST_CASE(mesh_lightmap_coordinates) {
  steps.step(0, [&engine]() {
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    for (const char *model : {"box", "sphere", "cylinder"}) {
      GameEntity entity = engine.create(model, Desc(model));
      Mesh &mesh = resources.getMesh(engine.get<Model>(entity.id()).meshHandle);
      const MeshGeometry before = mesh.readGeometry();
      const uint64_t revision = mesh.revision();
      const auto uvs = mesh.makeLightmapUvs();
      CHECK(uvs != nullptr);
      if (!uvs)
        continue;
      CHECK(mesh.applyLightmapUvs(uvs));
      CHECK(mesh.applyLightmapUvs(uvs)); // it has them
      CHECK(mesh.revision() > revision);
      CHECK(mesh.makeLightmapUvs() == uvs);
      const MeshGeometry after = mesh.readGeometry();
      CHECK_EQ(after.indices.size(), before.indices.size());
      CHECK_EQ(after.vertices.size(), uvs->uvs.size());
      bool same = after.indices.size() == before.indices.size();
      for (size_t i = 0; same && i < after.indices.size(); ++i)
        same = after.vertices[after.indices[i]] == before.vertices[before.indices[i]];
      CHECK(same);
      const int size = 128;
      std::vector<int> owner(size * size, -1);
      int overlaps = 0, covered = 0;
      for (size_t t = 0; t + 2 < after.indices.size(); t += 3) {
        const glm::vec2 a = uvs->uvs[after.indices[t]], b = uvs->uvs[after.indices[t + 1]],
                        c = uvs->uvs[after.indices[t + 2]];
        for (const glm::vec2 &p : {a, b, c})
          CHECK(p.x >= 0.0f && p.y >= 0.0f && p.x <= 1.0f && p.y <= 1.0f);
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (std::abs(area) < 1e-9f)
          continue;
        for (int i = 0; i < size * size; ++i) {
          const glm::vec2 p((i % size + 0.5f) / size, (i / size + 0.5f) / size);
          const float wb = ((p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y)) / area;
          const float wc = ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) / area;
          if (wb < 0.001f || wc < 0.001f || wb + wc > 0.999f)
            continue;
          overlaps += owner[i] >= 0 ? 1 : 0;
          covered += owner[i] < 0 ? 1 : 0;
          owner[i] = static_cast<int>(t);
        }
      }
      printf("[lightmap uvs] %s: %zu -> %zu vertices, %.0f%% used\n", model, before.vertices.size(),
             after.vertices.size(), 100.0f * covered / (size * size));
      CHECK_EQ(overlaps, 0);
      CHECK(covered > size * size / 4);
      // Not for another mesh
      auto other = std::make_shared<LightmapUvs>(*uvs);
      other->meshHash ^= 1;
      CHECK(!mesh.applyLightmapUvs(other));
    }
  });
  steps.step(3, []() {}); // nothing goes wrong
}

// On a coarse lightmap the sides of a box stay apart: closer than two texels, the filtering brings one's light to
// another
TEST_CASE(mesh_lightmap_coordinates_keep_apart_on_a_coarse_lightmap) {
  steps.step(0, [&engine]() {
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    GameEntity entity = engine.create("box", Desc("box"));
    Mesh &mesh = resources.getMesh(engine.get<Model>(entity.id()).meshHandle);
    const float texelsPerUnit = 8.0f; // about 25 texels across
    const auto uvs = mesh.makeLightmapUvs(texelsPerUnit);
    CHECK(uvs != nullptr && mesh.applyLightmapUvs(uvs));
    if (!uvs)
      return;
    const MeshGeometry geometry = mesh.readGeometry();
    std::vector<glm::vec3> normals; // of each side, with the rectangle it takes
    std::vector<glm::vec4> rects;
    double area = 0.0, uvArea = 0.0;
    for (size_t t = 0; t + 2 < geometry.indices.size(); t += 3) {
      const uint32_t *index = &geometry.indices[t];
      const glm::vec3 a = geometry.vertices[index[0]].position;
      const glm::vec3 across =
          glm::cross(geometry.vertices[index[1]].position - a, geometry.vertices[index[2]].position - a);
      const glm::vec2 u = uvs->uvs[index[1]] - uvs->uvs[index[0]], v = uvs->uvs[index[2]] - uvs->uvs[index[0]];
      area += 0.5 * glm::length(across);
      uvArea += 0.5 * std::abs(u.x * v.y - u.y * v.x);
      const glm::vec3 normal = glm::normalize(across);
      size_t side = 0;
      while (side < normals.size() && glm::dot(normals[side], normal) < 0.99f)
        ++side;
      if (side == normals.size()) {
        normals.push_back(normal);
        rects.emplace_back(1.0f, 1.0f, 0.0f, 0.0f);
      }
      for (int corner = 0; corner < 3; ++corner) {
        const glm::vec2 uv = uvs->uvs[index[corner]];
        rects[side] = {std::min(rects[side].x, uv.x), std::min(rects[side].y, uv.y), std::max(rects[side].z, uv.x),
                       std::max(rects[side].w, uv.y)};
      }
    }
    CHECK_EQ(rects.size(), size_t(6));
    const float size = static_cast<float>(std::sqrt(area / uvArea)) * texelsPerUnit; // the lightmap's, in texels
    float closest = 1e9f;
    for (size_t i = 0; i < rects.size(); ++i)
      for (size_t j = 0; j < i; ++j)
        closest = std::min(closest, size * std::max(std::max(rects[i].x - rects[j].z, rects[j].x - rects[i].z),
                                                    std::max(rects[i].y - rects[j].w, rects[j].y - rects[i].w)));
    printf("[lightmap uvs] %.1f texels across, the sides %.2f apart\n", size, closest);
    CHECK(closest > 1.5f);
  });
}

TEST_CASE(lightmap_files_scenes_and_staleness) {
  const std::string dir = testing::tempDir("lightmap_files");
  const std::string file = dir + "/room.lightmap", scene = dir + "/scene.json";
  steps.step(0, [&engine, file, scene]() {
    makeCorner(engine, LightMode::Baked);
    box(engine, "Small", {3, 0.5f, 0}, glm::vec3(1.0f), glm::vec3(0.8f));
    engine.get<Model>(engine.find("Small").id()).lightmapScale = 0.0f; // left to the light probes
    const Entity map = makeLightmap(engine, file, 2.0f);
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK(!engine.isLightingStale(map));
    engine.get<Lightmap>(map).texelsPerUnit = 3.0f;
    CHECK(engine.isLightingStale(map));
    engine.get<Lightmap>(map).texelsPerUnit = 2.0f;
    engine.get<Light>(engine.find("Lamp").id()).color = glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(engine.isLightingStale(map));
    engine.get<Light>(engine.find("Lamp").id()).color = glm::vec3(1.0f, 0.9f, 0.8f);
    CHECK(!engine.isLightingStale(map));
    const LightmapData *data = mapsOf(engine).data(map);
    CHECK(data != nullptr);
    if (data) {
      CHECK(data->valid());
      CHECK_EQ(data->surfaces.size(), size_t(2));
      CHECK_EQ(data->meshes.size(), size_t(1)); // both are boxes
      LightmapData copy;
      std::string why;
      CHECK(readLightmapFile(file, copy, why));
      CHECK_EQ(copy.hash, data->hash);
      CHECK(copy.texels == data->texels);
      CHECK_EQ(copy.lights.size(), size_t(1));
    }
    CHECK(testing::saveWholeScene(engine, scene));
  });
  steps.step(0, [&engine, scene]() { engine.loadScene(scene); });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(3, [&engine]() {
    CHECK_EQ(mapsOf(engine).surfaceCount(), 2);
    CHECK(engine.entity(engine.find("Lightmap").id()).has("Lightmap"));
    CHECK_NEAR(engine.get<Model>(engine.find("Small").id()).lightmapScale, 0.0f, 1e-6f);
    CHECK(engine.get<Light>(engine.find("Lamp").id()).mode == LightMode::Baked);
    CHECK_EQ(engine.getSystemManager().getSystem<LightSystem>().visibleLightCount(), 0);
    CHECK(!engine.isLightingStale(engine.find("Lightmap").id()));
  });
  for (const char *damage : {"garbage", "short", "version", "counts"}) {
    steps.step(0, [&engine, file, scene, damage]() {
      std::ifstream in(file, std::ios::binary);
      std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      in.close();
      std::ofstream(file + ".keep", std::ios::binary) << bytes;
      const std::string kind = damage;
      if (kind == "garbage")
        bytes = "not a lightmap";
      else if (kind == "short")
        bytes.resize(bytes.size() / 2);
      else if (kind == "version")
        bytes[4] = 99;
      else
        for (size_t i = 16; i < 64 && i < bytes.size(); ++i)
          bytes[i] = 0x7f;
      std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
      engine.loadScene(scene);
    });
    steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
    steps.step(3, [&engine, file]() {
      CHECK(mapsOf(engine).empty());
      CHECK_EQ(engine.getSystemManager().getSystem<LightSystem>().visibleLightCount(), 1); // shining in real time
      std::filesystem::copy_file(file + ".keep", file, std::filesystem::copy_options::overwrite_existing);
    });
  }
}

// A scene cannot have a bake write over a file of another kind
TEST_CASE(lighting_bake_writes_only_its_own_kind_of_file) {
  const std::string dir = testing::tempDir("lightmap_guard");
  const std::string precious = dir + "/precious.txt";
  steps.step(0, [&engine, precious, dir]() {
    std::ofstream(precious) << "keep me";
    makeCorner(engine, LightMode::Baked);
    const Entity map = makeLightmap(engine, precious, 1.0f);
    CHECK_EQ(engine.bakeLighting(), 1);
    const std::string written = engine.get<Lightmap>(map).bakedPath;
    CHECK(written != precious);
    std::ifstream in(precious);
    std::string text;
    std::getline(in, text);
    CHECK_EQ(text, std::string("keep me"));
    // (it went to the engine's own assets folder)
    const std::filesystem::path path(EngineConfig::resolveAsset(written));
    CHECK(path.extension() == ".lightmap");
    std::filesystem::remove(path);
    std::error_code error;
    std::filesystem::remove(path.parent_path(), error); // when they are empty
    std::filesystem::remove(path.parent_path().parent_path(), error);
  });
}

// When the lightmap cannot be written, the probes are not given the light its lights still shine in real time
TEST_CASE(lighting_bake_that_cannot_write_its_lightmap_changes_nothing) {
  const std::string dir = testing::tempDir("lightmap_unwritable");
  steps.step(0, [&engine, dir]() {
    makeCorner(engine, LightMode::Baked);
    std::filesystem::create_directories(dir + "/room.lightmap"); // a folder where the file should go
    makeLightmap(engine, dir + "/room.lightmap", 1.0f);
    Entity volume = engine.entities()
                        .create("Volume")
                        .withTransform(glm::vec3(0.0f, 3.0f, 0.0f))
                        .withComponent<LightProbeVolume>()
                        .build();
    LightProbeVolume &component = engine.get<LightProbeVolume>(volume);
    component.size = glm::vec3(8.0f, 4.0f, 8.0f);
    component.spacing = 4.0f;
    component.bakedPath = dir + "/room.lightprobes";
    CHECK_EQ(engine.bakeLighting(), 0);
    CHECK(!std::filesystem::exists(dir + "/room.lightprobes"));
    CHECK(renderOf(engine).lightProbes().data(volume) == nullptr);
  });
}
