// What a crash review found: files edited by hand with values of the wrong type, numbers a script passes, the editor's
// selection of an entity the game destroyed. Each must be refused or shrugged off, the engine going on.

#include "components/camera.h"
#include "components/characterController.h"
#include "components/cubemap.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/model.h"
#include "components/particleEmitter.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editor/scatterBrush.h"
#include "engine/engine.h"
#include "engine/gameProgress.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/fileCache.h"
#include "foundation/guarded.h"
#include "foundation/jsonFile.h"
#include "foundation/logger.h"
#include "gpu/gpu.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/textureUploader.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <vector>

namespace {
// A .glb file: the JSON chunk, then the binary one
std::string writeGlb(const char *name, std::string json, std::vector<uint8_t> bin) {
  while (json.size() % 4)
    json.push_back(' ');
  while (bin.size() % 4)
    bin.push_back(0);
  std::vector<uint8_t> file;
  auto u32 = [&file](uint32_t v) {
    for (int i = 0; i < 4; ++i)
      file.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  u32(0x46546C67);
  u32(2);
  u32(static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
  u32(static_cast<uint32_t>(json.size()));
  u32(0x4E4F534A);
  file.insert(file.end(), json.begin(), json.end());
  u32(static_cast<uint32_t>(bin.size()));
  u32(0x004E4942);
  file.insert(file.end(), bin.begin(), bin.end());
  const std::string path = testing::tempDir("robust_glb") + "/" + name;
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(file.data()), file.size());
  return path;
}

template <typename T> void append(std::vector<uint8_t> &bytes, std::initializer_list<T> values) {
  for (T value : values) {
    uint8_t raw[sizeof(T)];
    std::memcpy(raw, &value, sizeof(T));
    bytes.insert(bytes.end(), raw, raw + sizeof(T));
  }
}

// One triangle's corners at bytes 0-35, then six 16-bit indices, the last three naming vertices it does not have
std::vector<uint8_t> triangleBytes() {
  std::vector<uint8_t> bin;
  append<float>(bin, {0, 0, 0, 1, 0, 0, 0, 1, 0});
  append<uint16_t>(bin, {0, 1, 2, 0, 1, 7});
  return bin;
}
const char *kTriangleAccessors = R"("buffers": [{"byteLength": 48}],
  "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 12}],
  "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                {"bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR"}])";
const char *kTriangleMesh = R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}])";

void forgetCachedMesh(const std::string &path) {
  std::error_code error;
  std::filesystem::remove(FileCache::entryPath("meshes", FileCache::canonicalKey(path), ".mesh"), error);
}

std::string writeScene(const char *name, const std::string &text) {
  const std::string path = testing::tempDir("robust_scenes") + "/" + name;
  std::ofstream(path) << text;
  return path;
}
} // namespace

TEST_CASE(scene_file_with_a_format_of_the_wrong_type_is_refused) {
  GameEntity keep = engine.create("Keep", Desc("box"));
  engine.loadScene(writeScene("format.json", R"({"format": 5, "version": "2", "entities": []})"));
  steps.step(5, [&engine, keep]() {
    CHECK(keep.valid()); // the scene it could not read leaves the current one alone
    CHECK(engine.find("Keep").valid());
  });
}

TEST_CASE(scene_file_with_entries_of_the_wrong_type_loads_what_it_can) {
  const std::string path = writeScene("entries.json", R"({"format": "keep-scene", "version": "two",
    "entities": [5, {"name": 7, "respawn": "yes", "components": 3},
                 {"name": "Ok", "components": {"Transform": {"position": [1, 2, 3]}}}]})");
  engine.loadScene(path);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene", 120);
  steps.step(2, [&engine]() {
    GameEntity ok = engine.find("Ok");
    CHECK(ok.valid());
    if (ok.valid())
      CHECK_NEAR(ok.position(), glm::vec3(1, 2, 3), 1e-4f);
  });
}

// A path longer than the system takes is a file that is not there: asking for it threw, and ended the game
TEST_CASE(paths_too_long_for_the_system_are_files_not_found) {
  const std::string endless(5000, 'x');
  CHECK(!PathUtils::exists(endless));
  CHECK(!PathUtils::isFile(endless));
  GameEntity box = engine.create("Box", Desc("box"));
  for (const char *ending : {"", ".glb", ".gltf", ".obj", ".fbx", ".png", ".json", ".mat.json", ".lua", ".wav"}) {
    const std::string path = endless + ending;
    engine.create("Model", Desc(path.c_str()));
    engine.preloadModel(path);
    CHECK(!engine.spawn(path).valid());
    CHECK(!box.setMaterial(path));
    box.setTexture(TextureSlot::Diffuse, path);
    box.setAnimator(path);
    engine.sound().play(path);
    engine.getComponentManager().addInPlace<Script>(engine.create("Scripted", Desc()).id(), path);
    engine.loadScene(path);
    steps.step(3, []() {});
  }
  const std::string scene = writeScene("long.json", R"({"format": "keep-scene", "version": 2, "entities": [
    {"name": "Long", "components": {"Transform": {}, "Model": {"path": ")" +
                                                        endless + R"(.glb"}, "Script": ")" + endless + R"(.lua"}}]})");
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene", 120);
  steps.step(3, [&engine]() { CHECK(engine.find("Long").valid()); });
}

// Text from a script can hold any byte, and JSON only takes UTF-8: writing it threw, also while the game was closing
TEST_CASE(text_that_is_not_utf8_is_saved_with_the_bad_bytes_replaced) {
  const std::string folder = testing::tempDir("robust_utf8"), bad = "caf\xe9";
  SaveData save;
  save.setFolder(folder);
  save.set("name", bad);
  save.set("score", 7);
  CHECK(save.write());
  SaveData again;
  again.setFolder(folder);
  CHECK_EQ(again.getNumber("score"), 7.0);
  CHECK_EQ(again.getString("name"), std::string("caf\xef\xbf\xbd"));
  CHECK(JsonFile::write(folder + "/file.json", nlohmann::json{{"name", bad}}));
  engine.create(bad, Desc("box"));
  CHECK(testing::saveWholeScene(engine, folder + "/scene.json"));
  engine.getSceneSerializer().fingerprint();
}

// A part number the model does not have (a box has one part): skipped, not a hidden-parts list billions long
TEST_CASE(scene_model_part_past_the_model_is_skipped) {
  const std::string path = writeScene("parts.json", R"({"format": "keep-scene", "version": 2,
    "entities": [{"name": "Box", "components": {"Model": {"path": "../assets/models/box/box.obj", "parts": [
      {"part": 2000000000, "visible": false}, {"part": -3, "visible": false},
      {"part": 0, "visible": false}]}}}]})");
  engine.loadScene(path);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene", 120);
  steps.step(2, [&engine]() {
    GameEntity box = engine.find("Box");
    CHECK(box.valid());
    if (!box.valid())
      return;
    const Model &model = engine.get<Model>(box.id());
    CHECK_EQ(model.hiddenParts.size(), size_t(1)); // the real part 0 was still read
    CHECK(!model.isPartVisible(0));
  });
}

// Components given to no entity (-1) are refused instead of writing before the start of the pool's table, and a
// component replaced by a copy of itself keeps its values (the copy is made before the old one is destroyed)
TEST_CASE(component_for_no_entity_is_refused_and_self_replacement_keeps_values) {
  ComponentManager &components = engine.getComponentManager();
  bool refused = false;
  try {
    components.addInPlace<Script>(Entity(-1), std::string("scripts/a.lua"));
  } catch (const std::out_of_range &) {
    refused = true;
  }
  CHECK(refused);
  CHECK(components.tryGet<Script>(Entity(-1)) == nullptr);

  GameEntity holder = engine.create("Holder", Desc());
  const std::string longPath(200, 'x'); // on the heap, so reading a destroyed copy would show
  components.addInPlace<Script>(holder.id(), longPath);
  components.addInPlace<Script>(holder.id(), components.get<Script>(holder.id()));
  CHECK_EQ(components.get<Script>(holder.id()).path, longPath);
  components.removeComponent<Script>(holder.id());
}

TEST_CASE(save_slot_with_values_of_the_wrong_type_is_listed_without_them) {
  const std::string folder = testing::tempDir("robust_slots");
  engine.save().values().setFolder(folder);
  std::ofstream(folder + "/slot_4.json") << R"({"format": "keep-save", "scene": 1, "savedAt": "x", "playTime": []})";
  std::ofstream(folder + "/slot_5.json") << R"({"format": 3})"; // not a slot: skipped
  const std::vector<SaveSlotInfo> slots = engine.save().slots().slots();
  CHECK_EQ(slots.size(), size_t(1));
  if (!slots.empty()) {
    CHECK_EQ(slots[0].slot, 4);
    CHECK_EQ(slots[0].scene, std::string());
    CHECK_NEAR(static_cast<float>(slots[0].playTime), 0.0f, 1e-6f);
  }
}

TEST_CASE(mouse_buttons_past_the_known_ones_read_as_up) {
  InputSystem &input = engine.getSystemManager().getSystem<InputSystem>();
  for (int button : {-1, 6, 99, 1000000}) {
    CHECK(!input.isMouseButtonDown(static_cast<MouseButton>(button)));
    CHECK(!input.wasMouseButtonPressed(static_cast<MouseButton>(button)));
    CHECK(!input.wasMouseButtonReleased(static_cast<MouseButton>(button)));
  }
}

TEST_CASE(editor_selection_lets_go_of_an_entity_the_game_destroyed) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0));
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(2, [&engine, target]() {
    engine.getSystemManager().getSystem<EditorUISystem>().selectOnly(target.id());
    engine.entity(target.id()).destroy();
  });
  steps.step(2, [&engine]() { CHECK_EQ(engine.getSystemManager().getSystem<EditorUISystem>().selectedEntity, -1); });
}

TEST_CASE(glb_triangles_with_indices_past_the_vertices_are_dropped) {
  const std::string path = writeGlb("indices.glb",
                                    std::string(R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}], )") +
                                        kTriangleMesh + ", " + kTriangleAccessors + "}",
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.vertices.size(), size_t(3));
  CHECK_EQ(data.indices.size(), size_t(3)); // the good triangle only
  for (uint32_t index : data.indices)
    CHECK(index < data.vertices.size());
}

TEST_CASE(glb_positions_counted_past_their_buffer_give_no_mesh) {
  // A billion vertices said, 36 bytes there: nothing is allocated for them
  const std::string path = writeGlb("positions.glb", std::string(R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}], "buffers": [{"byteLength": 48}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 1000000000, "type": "VEC3"}]})"),
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK(data.vertices.empty());
}

TEST_CASE(glb_nodes_in_a_cycle_load_once) {
  const std::string path = writeGlb("cycle.glb",
                                    std::string(R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "children": [1]}, {"children": [0]}], )") +
                                        kTriangleMesh + ", " + kTriangleAccessors + "}",
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.indices.size(), size_t(3));
}

TEST_CASE(glb_skin_joints_that_do_not_exist_move_nothing) {
  // The skin names node 9 (there are two), and a vertex names joint 5 (the skin has two)
  std::vector<uint8_t> bin;
  append<float>(bin, {0, 0, 0, 1, 0, 0, 0, 1, 0});
  append<uint16_t>(bin, {0, 1, 2, 0});
  append<uint8_t>(bin, {0, 0, 0, 0, 5, 0, 0, 0, 1, 0, 0, 0});
  append<float>(bin, {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
  const std::string path = writeGlb("skin.glb", R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0, 1]}], "nodes": [{"mesh": 0, "skin": 0}, {"name": "bone"}],
    "skins": [{"joints": [1, 9]}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 2, "WEIGHTS_0": 3}, "indices": 1}]}],
    "buffers": [{"byteLength": 104}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 6},
                    {"buffer": 0, "byteOffset": 44, "byteLength": 12}, {"buffer": 0, "byteOffset": 56, "byteLength": 48}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                  {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"},
                  {"bufferView": 2, "componentType": 5121, "count": 3, "type": "VEC4"},
                  {"bufferView": 3, "componentType": 5126, "count": 3, "type": "VEC4"}]})",
                                    bin);
  const MeshData data = Mesh::parse(path);
  CHECK(data.animation != nullptr);
  if (!data.animation)
    return;
  const Skeleton &skeleton = data.animation->skeleton;
  CHECK_EQ(skeleton.jointNodes.size(), size_t(2));
  for (int node : skeleton.jointNodes)
    CHECK(node >= 0 && node < static_cast<int>(skeleton.nodes.size()));
  CHECK_EQ(data.skin.size(), size_t(3));
  for (const VertexSkin &skin : data.skin)
    for (int k = 0; k < 4; ++k)
      if (skin.weights[k] > 0.0f)
        CHECK(skin.joints[k] >= 0.0f && skin.joints[k] < 2.0f);
}

TEST_CASE(mesh_cache_entry_with_an_index_past_the_vertices_is_parsed_again) {
  const std::string path = writeGlb("cached.glb",
                                    std::string(R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}], )") +
                                        kTriangleMesh + ", " + kTriangleAccessors + "}",
                                    triangleBytes());
  Mesh::parse(path);
  CHECK(Mesh::parse(path).fromCache);
  // Header: magic, version, vertex size, the source's stamp (40 bytes); then the vertices, then the indices
  const std::string entry = FileCache::entryPath("meshes", FileCache::canonicalKey(path), ".mesh");
  std::fstream file(entry, std::ios::in | std::ios::out | std::ios::binary);
  uint64_t vertexCount = 0;
  file.seekg(40);
  file.read(reinterpret_cast<char *>(&vertexCount), sizeof(vertexCount));
  CHECK_EQ(vertexCount, uint64_t(3));
  file.seekp(static_cast<std::streamoff>(40 + 8 + vertexCount * sizeof(Vertex) + 8));
  const uint32_t wrong = 999999;
  file.write(reinterpret_cast<const char *>(&wrong), sizeof(wrong));
  file.close();

  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK(!data.fromCache);
  CHECK_EQ(data.indices.size(), size_t(3));
  for (uint32_t index : data.indices)
    CHECK(index < data.vertices.size());
}

TEST_CASE(cache_reader_refuses_a_count_larger_than_the_file) {
  const std::string path = testing::tempDir("robust_cache") + "/entry.bin";
  {
    FileCache::Writer writer(path);
    writer.value(uint64_t(1) << 31); // an array "of two billion floats", with nothing after it
    CHECK(writer.commit());
  }
  FileCache::Reader reader(path);
  std::vector<float> items;
  CHECK(!reader.array(items));
  CHECK(items.size() < 1000); // refused before the 8 GB were allocated
}

TEST_CASE(destroying_a_group_of_many_children_is_quick) {
  // A scatter group: thousands of children under one entity, removed at once
  GameEntity group = engine.create("Group", Desc());
  std::vector<Entity> children;
  for (int i = 0; i < 20000; ++i) {
    GameEntity child = engine.create("Child", Desc());
    child.setParent(group);
    children.push_back(child.id());
  }
  GameEntity other = engine.create("Other", Desc());
  GameEntity otherChild = engine.create("OtherChild", Desc());
  otherChild.setParent(other);
  const auto start = std::chrono::steady_clock::now();
  group.destroy();
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  std::printf("destroying 20000 children took %.3f s\n", seconds);
  CHECK(seconds < 3.0);
  steps.step(2, [&engine, children, other, otherChild]() {
    for (Entity child : children)
      CHECK(!engine.entity(child).valid());
    CHECK(other.valid());
    CHECK(otherChild.valid());
  });
}

namespace {
// A file of `count` nodes built by `nodes` (the JSON of the node array's entries), the triangle mesh on `meshNode`
std::string writeNodesGlb(const char *name, const std::string &nodes) {
  return writeGlb(name,
                  std::string(R"({"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [)") +
                      nodes + "], " + kTriangleMesh + ", " + kTriangleAccessors + "}",
                  triangleBytes());
}
} // namespace

TEST_CASE(glb_children_shared_level_after_level_load_quickly_and_once) {
  // 30 diamonds: each top node has two children that both name the next top node, 2^30 paths to the last
  std::string nodes;
  for (int k = 0; k < 30; ++k) {
    const int top = 3 * k, next = 3 * (k + 1);
    nodes += "{\"children\": [" + std::to_string(top + 1) + ", " + std::to_string(top + 2) + "]}, ";
    nodes += "{\"children\": [" + std::to_string(next) + "]}, {\"children\": [" + std::to_string(next) + "]}, ";
  }
  nodes += R"({"mesh": 0})";
  const std::string path = writeNodesGlb("diamonds.glb", nodes);
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.indices.size(), size_t(3));
}

TEST_CASE(glb_a_very_deep_node_chain_loads) {
  // 100000 levels: deeper than any thread's stack would allow a recursive walk
  std::string nodes;
  const int depth = 100000;
  for (int i = 0; i < depth; ++i)
    nodes += "{\"children\": [" + std::to_string(i + 1) + "]}, ";
  nodes += R"({"mesh": 0})";
  const std::string path = writeNodesGlb("deep.glb", nodes);
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.indices.size(), size_t(3));
}

TEST_CASE(glb_primitive_whose_indices_are_outside_their_buffer_is_skipped) {
  // Two primitives: the first's index accessor says 600 indices in a 12-byte view, the second is whole
  const std::string path = writeGlb("badindices.glb", R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 2}, {"attributes": {"POSITION": 0}, "indices": 1}]}],
    "buffers": [{"byteLength": 48}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 12}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                  {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"},
                  {"bufferView": 1, "componentType": 5123, "count": 600, "type": "SCALAR"}]})",
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.vertices.size(), size_t(3)); // the skipped primitive's vertices are gone too
  CHECK_EQ(data.indices.size(), size_t(3));
  CHECK_EQ(data.submeshes.size(), size_t(1));
}

TEST_CASE(glb_accessor_count_that_wraps_around_gives_no_mesh) {
  // 2^62 + 1 vertices of 12 bytes: the size of all but the last is 3 * 2^64, which is 0 in 64 bits
  const std::string path = writeGlb("wraps.glb", R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}], "buffers": [{"byteLength": 48}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 4611686018427387905, "type": "VEC3"}]})",
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK(data.vertices.empty());
}

TEST_CASE(glb_animation_and_skin_data_of_the_wrong_size_is_left_out) {
  // Clips whose times or values say more keys than there is data for (two billion would take 32 GB), and inverse bind
  // matrices of one number each, at the end of the buffer
  const std::string path = writeGlb("badclips.glb",
                                    std::string(R"({"asset": {"version": "2.0"}, "scene": 0,
    "scenes": [{"nodes": [0, 1]}], "nodes": [{"mesh": 0, "skin": 0}, {"name": "bone"}],
    "skins": [{"joints": [1], "inverseBindMatrices": 5}],
    "animations": [{"name": "values", "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}],
                    "samplers": [{"input": 2, "output": 3}]},
                   {"name": "times", "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}],
                    "samplers": [{"input": 4, "output": 0}]}], )") +
                                        kTriangleMesh +
                                        R"(, "buffers": [{"byteLength": 48}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 12},
                    {"buffer": 0, "byteOffset": 44, "byteLength": 4}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                  {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"},
                  {"bufferView": 0, "componentType": 5126, "count": 2, "type": "SCALAR"},
                  {"bufferView": 0, "componentType": 5126, "count": 2000000000, "type": "VEC3"},
                  {"bufferView": 0, "componentType": 5126, "count": 2000000000, "type": "SCALAR"},
                  {"bufferView": 2, "componentType": 5126, "count": 1, "type": "SCALAR"}]})",
                                    triangleBytes());
  const MeshData data = Mesh::parse(path);
  CHECK(data.animation != nullptr);
  if (!data.animation)
    return;
  CHECK_EQ(data.animation->clips.size(), size_t(2));
  size_t keys = 0;
  for (const AnimationClip &clip : data.animation->clips) {
    for (const AnimationChannel &channel : clip.channels)
      keys += channel.values.size();
    for (const AnimationTrack &track : clip.tracks)
      keys += track.times.size();
  }
  CHECK(keys < 100);
  CHECK_EQ(data.animation->skeleton.inverseBind.size(), size_t(1));
  CHECK(data.animation->skeleton.inverseBind[0] == glm::mat4(1.0f));
}

TEST_CASE(gltf_with_lists_where_objects_go_is_refused) {
  for (const char *part : {R"("nodes": [["x"]])", R"("meshes": [{"primitives": [[1, 2]]}])", R"("materials": [[1]])",
                           R"("animations": [{"channels": [], "samplers": [[1, "x"]]}])"}) {
    const std::string path = testing::tempDir("robust_glb") + "/lists.gltf";
    std::ofstream(path) << R"({"asset": {"version": "2.0"}, "scenes": [{"nodes": [0]}], )" << part << "}";
    CHECK(Mesh::parse(path).vertices.empty());
  }
}

TEST_CASE(obj_faces_with_corners_the_file_does_not_have_are_dropped) {
  const std::string path = testing::tempDir("robust_obj") + "/faces.obj";
  // A good triangle; one with a vertex past the list; normals and texture coordinates past theirs; faces of one and
  // two corners
  std::ofstream(path) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nvt 0 0\n"
                         "f 1/1/1 2/1/1 3/1/1\nf 1 2 99999999\nf 1/7000000/8000000 2/1/1 3/1/1\nf 1\nf 1 2\n";
  const MeshData data = Mesh::parse(path);
  forgetCachedMesh(path);
  CHECK_EQ(data.indices.size(), size_t(6)); // the first, and the one whose vertices are there
  for (uint32_t index : data.indices)
    CHECK(index < data.vertices.size());
  for (const Vertex &vertex : data.vertices)
    CHECK(glm::length(vertex.normal) > 0.9f && glm::length(vertex.normal) < 1.1f);
}

TEST_CASE(compressed_texture_with_a_short_level_is_not_uploaded) {
  // 5x3 in BC5 (16 bytes per 4x4 block): levels of 2, 1 and 1 blocks
  DecodedImage good;
  good.width = 5;
  good.height = 3;
  good.channels = 3;
  good.compressedFormat = gpu::Format::BC5;
  good.compressedLevels = {std::vector<uint8_t>(32, 0), std::vector<uint8_t>(16, 0), std::vector<uint8_t>(16, 0)};
  DecodedImage shortLevel = good;
  shortLevel.compressedLevels[0].resize(16);

  gpu::Texture goodTexture = TextureUploader::upload(good);
  gpu::Texture shortTexture = TextureUploader::upload(shortLevel);
  CHECK_EQ(gpu::descOf(goodTexture).width, 5);
  CHECK_EQ(gpu::descOf(shortTexture).width, 1); // the 1x1 magenta stand-in
  TextureUploader::pump(1 << 20);
  gpu::destroy(goodTexture);
  gpu::destroy(shortTexture);
}

namespace {
bool finite(const glm::mat4 &m) {
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r)
      if (!std::isfinite(m[c][r]))
        return false;
  return true;
}
bool finite(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
} // namespace

TEST_CASE(camera_looking_at_itself_or_straight_down_keeps_a_view) {
  const CameraSystem &cameras = engine.getSystemManager().getSystem<CameraSystem>();
  Camera camera;
  camera.lookAt(glm::vec3(0, 2, 0), glm::vec3(0, 2, -5));
  const glm::vec3 before = camera.front;
  camera.lookAt(glm::vec3(1, 2, 3), glm::vec3(1, 2, 3)); // no direction: keeps facing where it did
  CHECK(camera.front == before);
  CHECK(camera.position == glm::vec3(1, 2, 3));
  CHECK(finite(cameras.getViewMatrix(camera)));
  camera.lookAt(glm::vec3(0, 10, 0), glm::vec3(0, 0, 0)); // along the world's up
  CHECK(finite(camera.front));
  CHECK(finite(cameras.getViewMatrix(camera)));
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(0, 10, 0));
  CHECK(finite(cameras.getViewMatrix(camera)));
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(1, 0, 0), glm::vec3(1, 0, 0)); // an up along the view
  CHECK(finite(cameras.getViewMatrix(camera)));
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(NAN, 0, 0));
  CHECK(finite(camera.front));

  // An ordinary camera keeps its up; straight down the top of the screen is where it faced, straight up behind it
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(0, -1, -2));
  CHECK(camera.viewUp() == glm::vec3(0, 1, 0));
  CHECK_NEAR(camera.front, glm::normalize(glm::vec3(0, -1, -2)), 1e-5f); // recovers after looking at itself
  camera.lookAt(glm::vec3(0, 10, 0), glm::vec3(0, 0, 0));
  const glm::vec3 down = camera.viewUp();
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(0, 10, 0));
  const glm::vec3 up = camera.viewUp();
  CHECK_NEAR(glm::length(down), 1.0f, 1e-5f);
  CHECK_NEAR(glm::dot(down, glm::vec3(0, 1, 0)), 0.0f, 1e-5f);
  CHECK_NEAR(down, -up, 1e-5f);
  camera.lookAt(glm::vec3(0, 0, 0), glm::vec3(0, 0, -1), glm::vec3(1, 1, 0)); // a rolled camera keeps its roll
  CHECK(camera.viewUp() == glm::vec3(1, 1, 0));
}

// The frame drawn next asked the entity for its camera, and the game ended there
TEST_CASE(active_camera_that_goes_leaves_the_game_running) {
  auto &cameras = engine.getSystemManager().getSystem<CameraSystem>();
  const Entity lamp = engine.createCameraEntity("Eye with a lamp", glm::vec3(0, 1, 5), 0.0f, 0.0f, 60.0f, true);
  engine.getComponentManager().addInPlace<Light>(lamp) = Light::point(glm::vec3(1.0f), 2.0f);
  steps.step(3, [&engine, &cameras, lamp] {
    CHECK_EQ(cameras.getActiveCamera(), lamp);
    engine.entity(lamp).destroy();
    CHECK_EQ(cameras.getActiveCamera(), -1);
  });
  steps.step(3, [&engine] {
    const Entity eye = engine.createCameraEntity("Eye", glm::vec3(0, 1, 5), 0.0f, 0.0f, 60.0f, true);
    engine.removeComponent<Camera>(eye);
  });
  steps.step(3, [&engine] { CHECK(engine.find("Eye").valid()); });
}

TEST_CASE(light_with_no_direction_points_down) {
  Light light;
  light.direction = glm::vec3(0.0f);
  CHECK(lightWorldDirection(light, nullptr) == glm::vec3(0, -1, 0));
  light.direction = glm::vec3(0, 0, -4); // a real direction is left as it is
  CHECK_NEAR(lightWorldDirection(light, nullptr), glm::vec3(0, 0, -4), 1e-6f);
}

TEST_CASE(particles_with_a_huge_rate_and_count_stay_bounded_and_finite) {
  GameEntity fx = engine.create("Fx", Desc().at(0, 1, 0));
  ParticleEmitter *emitter = fx.addParticles();
  emitter->emitRate = 1e30f;
  emitter->maxParticles = 1000000000;
  GameEntity orbit = engine.create("Orbit", Desc().at(0, 1, 0));
  ParticleEmitter *orbiting = orbit.addParticles();
  // Born on the point they orbit, and straight above it: no tangent to follow, no distance to divide by
  orbiting->attractMode = true;
  orbiting->emitTangentially = true;
  orbiting->attractPointRelative = true;
  orbiting->attractStrength = 2.0f;
  orbiting->tangentStrength = 1.0f;
  orbiting->emissionShape = EmissionShape::Cone;
  orbiting->emitRate = 100.0f;
  steps.step(3, [fx, orbit]() {
    const ParticleEmitter *emitter = fx.particles();
    CHECK(emitter && emitter->particles.size() <= 100000u);
    CHECK(emitter && !emitter->particles.empty());
    const ParticleEmitter *orbiting = orbit.particles();
    CHECK(orbiting && !orbiting->particles.empty());
    if (orbiting)
      for (const Particle &particle : orbiting->particles) {
        CHECK(finite(particle.position));
        CHECK(finite(particle.velocity));
      }
  });
}

TEST_CASE(nav_nearest_with_a_huge_radius_or_a_nan_point_answers_at_once) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(20, 1, 20).body(BodyType::Static));
  CHECK(engine.navigation().build(glm::vec3(-10, -1, -10), glm::vec3(10, 4, 10)));
  const auto start = std::chrono::steady_clock::now();
  const auto far = engine.navigation().nearestWalkable(glm::vec3(500, 0, 0), 1e9f);
  const auto nan = engine.navigation().nearestWalkable(glm::vec3(NAN, 0, 0), 5.0f);
  const auto outside = engine.navigation().nearestWalkable(glm::vec3(500, 0, 0), 5.0f);
  const auto beyond = engine.navigation().nearestWalkable(glm::vec3(0, 0, 1e33f), INFINITY); // its square is infinite
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(seconds < 1.0);
  CHECK(far.has_value());
  if (far)
    CHECK(far->x > 9.0f && far->x <= 10.01f); // the floor's edge nearest to it
  CHECK(!nan.has_value());
  CHECK(!outside.has_value());
  CHECK(!beyond.has_value());
}

// The engine stops with a message, as on any error, instead of drawing on, waiting for good or crashing
TEST_CASE(gpu_that_stops_answering_ends_the_game) {
  engine.create("Box", Desc("box"));
  testing::context().expectsEnd = true;
  const GameEntity probe = engine.create("Probe", Desc().at(0, 1, 0));
  engine.getComponentManager().addInPlace<Cubemap>(probe.id()).resolution = 64;
  steps.step(3, [&engine, probe] {
    auto &render = engine.getSystemManager().getSystem<RenderSystem>();
    gpu::simulateFailure(gpu::Failure::Lost);
    // What is read back from it is nothing, not a black picture that would replace a good file
    const auto captured = render.captureProbe(engine.getSystemManager(), engine.getComponentManager(), probe.id());
    CHECK(!captured || !captured->valid());
    CHECK(!render.getRenderer().saveScreenshot(testing::tempDir("robust_lost") + "/black.bmp"));
  });
  steps.step(3, [] {});
}

TEST_CASE(gpu_without_memory_for_a_frame_ends_the_game) {
  engine.create("Box", Desc("box"));
  engine.create("Fx").addParticles();
  const GameEntity lamp = engine.create("Lamp", Desc().at(0, 2, 0));
  engine.getComponentManager().addInPlace<Light>(lamp.id()) = Light::point(glm::vec3(1.0f), 2.0f);
  testing::context().expectsEnd = true;
  steps.step(3, [] {
    gpu::simulateFailure(gpu::Failure::OutOfMemory);
    // More than the blocks the frame has already: everything it draws with is asked for after this
    for (int i = 0; i < 64; ++i) {
      const gpu::Slice slice = gpu::allocate(4 * 1024 * 1024);
      CHECK(slice.data != nullptr);
      if (slice.data)
        std::memset(slice.data, 1, 4 * 1024 * 1024);
    }
    CHECK(gpu::failure() == gpu::Failure::OutOfMemory);
  });
  steps.step(3, [] {});
}

// An exception while a file is read, on whatever thread, is a file that could not be read
TEST_CASE(files_there_is_no_memory_to_read_leave_the_game_running) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const std::string dir = testing::tempDir("robust_memory");
  const std::string scene = writeScene("memory.json", R"({"format": "keep-scene", "version": 2, "entities": []})");
  Guarded::s_outOfMemory = true;
  const uint64_t start = Logger::lastSequence();
  resources.preloadModel("../assets/models/box.obj?ahead"); // (names nothing has loaded yet)
  resources.preloadTextures({{"../assets/textures/ahead.png", TextureKind::Color}});
  CHECK(resources.loadTexture("../assets/textures/ahead.png", TextureKind::Color)); // the magenta of a missing one
  GameEntity model = engine.create("Model", Desc("../assets/models/now.glb"));
  engine.loadScene(scene);
  steps.step(30, [&engine, model, start]() {
    CHECK(model.valid()); // (the scene that could not be read left what was there)
    size_t said = 0;
    for (const Logger::Line &line : Logger::recent(start, Logger::Level::Error))
      said += line.text.find("There is not enough memory to read") != std::string::npos;
    CHECK(said >= 4u);
    Guarded::s_outOfMemory = false;
    engine.create("Later", Desc("box"));
  });
  steps.step(3, [&engine]() { CHECK(engine.find("Later").valid()); });
}

TEST_CASE(guarded_read_gives_the_failure_and_says_why) {
  const uint64_t start = Logger::lastSequence();
  CHECK_EQ(Guarded::read("a", [] { return 5; }, -1), 5);
  CHECK_EQ(Guarded::read("the thing", []() -> int { throw std::runtime_error("odd bytes"); }, -1), -1);
  const auto lines = Logger::recent(start, Logger::Level::Error);
  CHECK(!lines.empty() && lines.back().text.find("Could not read the thing: odd bytes") != std::string::npos);
}

TEST_CASE(physics_survives_a_nan_time_step) {
  GameEntity box = engine.create("Box", Desc("box").at(0, 5, 0).body(BodyType::Dynamic));
  steps.step(1, [&engine]() { engine.getSystemManager().getSystem<PhysicsSystem>().update(NAN); });
  steps.step(30, [box]() { CHECK(box.position().y < 4.9f); }); // still falling
}

// Ignored, with one warning per entity and kind, whether or not the body exists yet: a NaN would spread to all it
// touches
TEST_CASE(physics_ignores_values_that_are_not_finite_and_warns_once) {
  const glm::vec3 bad[] = {glm::vec3(NAN, 0, 0), glm::vec3(0, INFINITY, 0), glm::vec3(0, 0, -INFINITY)};
  auto spoil = [bad](GameEntity box) {
    for (const glm::vec3 &value : bad) {
      box.setVelocity(value);
      box.setAngularVelocity(value);
      box.impulse(value);
      box.force(value);
      box.torque(value);
      box.angularImpulse(value);
      box.impulseAt(value, glm::vec3(0));
      box.impulseAt(glm::vec3(1), value);
      box.forceAt(value, glm::vec3(0));
      box.forceAt(glm::vec3(1), value);
    }
  };
  auto warnings = [](uint64_t after, const std::string &text) {
    size_t count = 0;
    for (const Logger::Line &line : Logger::recent(after, Logger::Level::Warn))
      count += line.text.find("[Physics] Ignored a") != std::string::npos && line.text.find(text) != std::string::npos;
    return count;
  };
  engine.physics().setGravity(glm::vec3(0));
  GameEntity box = engine.create("Spoiled", Desc("box").at(0, 5, 0).body(BodyType::Dynamic));
  GameEntity neighbour = engine.create("Neighbour", Desc("box").at(3, 5, 0).body(BodyType::Dynamic));
  const uint64_t start = Logger::lastSequence();
  box.setVelocity(glm::vec3(0, 0, 2)); // the body does not exist yet
  spoil(box);
  CHECK_EQ(warnings(start, "'Spoiled'"), 8u); // six kinds and the two points
  steps.step(10, [&engine, box, spoil, warnings, start]() {
    CHECK_NEAR(box.velocity(), glm::vec3(0, 0, 2), 0.05f); // the good velocity stayed
    CHECK_NEAR(box.angularVelocity(), glm::vec3(0), 1e-3f);
    spoil(box);
    engine.physics().setGravity(glm::vec3(0, NAN, 0));
    engine.physics().setGravity(glm::vec3(0, INFINITY, 0));
    CHECK_EQ(engine.physics().gravity(), glm::vec3(0));
    CHECK_EQ(warnings(start, "'Spoiled'"), 8u); // no more than before
    CHECK_EQ(warnings(start, "gravity"), 1u);
  });
  steps.step(10, [box, neighbour]() mutable {
    CHECK(finite(box.position()) && box.position().z > 0.1f);
    CHECK_NEAR(box.velocity(), glm::vec3(0, 0, 2), 0.05f);
    CHECK_NEAR(box.position().x, 0.0f, 1e-3f);
    CHECK_NEAR(neighbour.position(), glm::vec3(3, 5, 0), 1e-3f);
    box.impulse(glm::vec3(0, 50, 0)); // a good one still works
  });
  steps.step(5, [box]() { CHECK(box.velocity().y > 0.0f); });
}

TEST_CASE(character_with_values_that_are_not_finite_stands_still_and_recovers) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(20, 1, 20).body(BodyType::Static));
  GameEntity hero = engine.create("Hero", Desc().at(0, 1, 0).character());
  steps.step(60, [&engine, hero]() {
    auto &controller = engine.get<CharacterController>(hero.id());
    CHECK(controller.onGround);
    controller.move = glm::vec3(NAN, 0, INFINITY);
    controller.jump = INFINITY;
    controller.gravityScale = NAN;
  });
  const uint64_t start = Logger::lastSequence();
  steps.step(10, [&engine, hero, start]() {
    size_t warnings = 0; // for the move, the jump and the gravity scale, over ten frames
    for (const Logger::Line &line : Logger::recent(start, Logger::Level::Warn))
      warnings += line.text.find("[Physics] Ignored a") != std::string::npos;
    CHECK_EQ(warnings, 3u);
    CHECK(finite(hero.position()));
    CHECK_NEAR(hero.position().x, 0.0f, 0.01f);
    CHECK(hero.position().y < 1.5f);
    auto &controller = engine.get<CharacterController>(hero.id());
    controller.gravityScale = 1.0f;
    controller.move = glm::vec3(3, 0, 0);
  });
  steps.step(30, [hero]() { CHECK(hero.position().x > 0.5f); });
}

TEST_CASE(nan_numbers_from_a_script_are_refused_or_ignored) {
  // A player setting: refused, the value before stays
  const double scale = std::get<double>(engine.settings().get("renderScale"));
  CHECK(!engine.settings().set("renderScale", PlayerSettings::Value(std::nan(""))));
  CHECK_NEAR(static_cast<float>(std::get<double>(engine.settings().get("renderScale"))), static_cast<float>(scale),
             1e-6f);
  // The engine's own setters
  engine.graphics().setRenderScale(NAN);
  CHECK(std::isfinite(engine.graphics().renderScale()));
  TimeSystem &time = engine.getSystemManager().getSystem<TimeSystem>();
  time.setTimeScale(NAN);
  CHECK_EQ(time.getTimeScale(), 0.0f);
  time.setTimeScale(1.0f);
  AudioSystem &audio = engine.getSystemManager().getSystem<AudioSystem>();
  audio.setMasterVolume(NAN);
  CHECK_EQ(audio.getMasterVolume(), 0.0f);
  audio.setMasterVolume(1.0f);
  engine.graphics().setLodBias(NAN);
  CHECK(std::isfinite(engine.graphics().lodBias()));
  // The scatter brush with a typed-in radius
  CHECK_EQ(scatterBrush::targetCount(NAN, 10.0f), 0);
  CHECK(scatterBrush::targetCount(1e30f, 1e30f) <= 1000000);
  steps.step(3, [&engine]() { CHECK(std::isfinite(engine.graphics().renderScale())); });
}
