// Shader graphs: nodes compile to the text of a custom surface shader (sizes widened and cut between ports, what only
// one stage has refused in the other, parameters and textures as fields of its Params), links never make a loop, the
// file keeps the graph, a material using a graph file draws what it says, and the editor's live preview replaces the
// file's version until it ends.

#include "components/camera.h"
#include "components/model.h"
#include "describe.h"
#include "editor/assetBrowser.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/shaderGraph.h"
#include "systems/app/stateSystem.h"
#include "systems/render/materialPreview.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include "texels.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace {
bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

int outputId(const ShaderGraph &graph) {
  for (const ShaderGraphNode &node : graph.nodes)
    if (node.kind == "output")
      return node.id;
  return 0;
}

// Output inputs by number (see the spec)
constexpr int kBaseColor = 0, kAlpha = 1, kEmission = 2, kNormal = 6, kAlphaClip = 8, kVertexOffset = 9;

std::string tempFile(const std::string &name) {
  static const std::string folder = testing::tempDir("shader_graph");
  return folder + "/" + name;
}

void writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}

// The color at the middle of a screenshot (0-255 per channel)
glm::vec3 centerOf(const std::string &bmpPath) {
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return glm::vec3(-1.0f);
  }
  const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2) * rgba->pitch + (rgba->w / 2) * 4;
  const glm::vec3 color(p[0], p[1], p[2]);
  SDL_DestroySurface(rgba);
  return color;
}

// A graph whose surface is unlit-looking color: Emission and Base Color from one constant color
ShaderGraph colorGraph(const glm::vec4 &color) {
  ShaderGraph graph = defaultShaderGraph();
  const int out = outputId(graph);
  const int c = graph.add("color", glm::vec2(0.0f));
  graph.find(c)->value = color;
  graph.connect(c, 0, out, kEmission);
  const int black = graph.add("vector3", glm::vec2(0.0f));
  graph.connect(black, 0, out, kBaseColor);
  return graph;
}
} // namespace

TEST_CASE(shader_graph_compiles_to_a_surface_shader) {
  // The new graph changes nothing: an empty surface() the parser takes
  {
    const ShaderGraphCompile empty = compileShaderGraph(defaultShaderGraph(), "a.shadergraph.json");
    CHECK(empty.error.empty());
    const CustomShaderCode code = parseCustomShader(empty.code);
    CHECK(code.error.empty());
    CHECK(code.hasSurface);
    CHECK(!code.hasVertex);
    CHECK(has(empty.code, "a.shadergraph.json"));
  }

  // A tint parameter times a texture's RGB to Base Color; a wave by time to Vertex Offset; noise to Alpha with a clip
  ShaderGraph graph = defaultShaderGraph();
  const int out = outputId(graph);
  const int tint = graph.add("parameter", glm::vec2(0.0f));
  graph.find(tint)->name = "tint";
  graph.find(tint)->option = static_cast<int>(ShaderGraphParamType::Color);
  graph.find(tint)->value = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f);
  const int map = graph.add("texture", glm::vec2(0.0f));
  CHECK_EQ(graph.find(map)->name, std::string("map"));
  const int multiply = graph.add("multiply", glm::vec2(0.0f));
  CHECK(graph.connect(tint, 0, multiply, 0));
  CHECK(graph.connect(map, 1, multiply, 1));
  CHECK(graph.connect(multiply, 0, out, kBaseColor));
  CHECK_EQ(shaderGraphOutputSize(graph, *graph.find(multiply), 0), 4); // the widest input: the color

  const int time = graph.add("time", glm::vec2(0.0f));
  const int sine = graph.add("sine", glm::vec2(0.0f));
  const int combine = graph.add("combine", glm::vec2(0.0f));
  CHECK(graph.connect(time, 0, sine, 0));
  CHECK(graph.connect(sine, 0, combine, 1));
  CHECK(graph.connect(combine, 1, out, kVertexOffset));
  const int noise = graph.add("noise", glm::vec2(0.0f));
  CHECK(graph.connect(noise, 0, out, kAlpha));
  const int clip = graph.add("float", glm::vec2(0.0f));
  graph.find(clip)->value.x = 0.3f;
  CHECK(graph.connect(clip, 0, out, kAlphaClip));

  const ShaderGraphCompile compiled = compileShaderGraph(graph);
  CHECK_EQ(compiled.error, std::string());
  CHECK(has(compiled.code, "struct Params {\n    vec4 tint;\n    Texture map;\n};"));
  CHECK(has(compiled.code, "const Params defaults = Params(vec4(1.0, 0.5, 0.25, 1.0), white);"));
  CHECK(has(compiled.code, "texture(params.map, s.uv)"));
  CHECK(has(compiled.code, "s.albedo = sg_" + std::to_string(multiply) + ".xyz;")); // 4 wide, cut to 3
  CHECK(has(compiled.code, "v.position += sg_" + std::to_string(combine) + ".xyz;"));
  CHECK(has(compiled.code, "cutBelow(s.alpha, 0.3);"));
  CHECK(has(compiled.code, "float sg_noise(vec2 p)"));
  const CustomShaderCode code = parseCustomShader(compiled.code);
  CHECK(code.error.empty());
  CHECK(code.hasVertex);
  CHECK(code.cutout);
  CHECK_EQ(code.params.size(), size_t(2));
  if (code.params.size() == 2) {
    CHECK(code.params[0].type == ShaderParamType::Vec4);
    CHECK_NEAR(code.params[0].defaultValue.y, 0.5f, 1e-6f);
    CHECK(code.params[1].type == ShaderParamType::Texture);
  }
  // The vertex stage reads no texture there, and the pixel stage has no vertex code
  CHECK(!has(code.vertexStage, "s.albedo ="));
  CHECK(!has(code.fragmentStage, "v.position +="));

  // Narrower to wider: UV into Base Color gets a zero; a float fills a vector
  ShaderGraph widen = defaultShaderGraph();
  const int uv = widen.add("uv", glm::vec2(0.0f));
  widen.connect(uv, 0, outputId(widen), kBaseColor);
  const int f = widen.add("float", glm::vec2(0.0f));
  widen.connect(f, 0, outputId(widen), kNormal);
  const ShaderGraphCompile widened = compileShaderGraph(widen);
  CHECK(has(widened.code, "s.albedo = vec3(s.uv, 0.0);"));
  CHECK(has(widened.code, "s.normal = normalize(vec3(0.0));"));

  // Blend and no shadow are pragmas
  widen.blend = true;
  widen.castShadows = false;
  const CustomShaderCode modes = parseCustomShader(compileShaderGraph(widen).code);
  CHECK(modes.blend);
  CHECK(!modes.castsShadow);
}

TEST_CASE(shader_graph_refuses_what_cannot_run) {
  // What only the pixel has cannot feed Vertex Offset, and the other way round; the error names the node
  {
    ShaderGraph graph = defaultShaderGraph();
    const int view = graph.add("viewDir", glm::vec2(0.0f));
    graph.connect(view, 0, outputId(graph), kVertexOffset);
    const ShaderGraphCompile result = compileShaderGraph(graph);
    CHECK(has(result.error, "Vertex Offset"));
    CHECK_EQ(result.errorNode, view);
    CHECK(result.code.empty());
  }
  {
    ShaderGraph graph = defaultShaderGraph();
    const int local = graph.add("localPosition", glm::vec2(0.0f));
    graph.connect(local, 0, outputId(graph), kBaseColor);
    CHECK_EQ(compileShaderGraph(graph).errorNode, local);
    // Through Vertex Offset it is fine
    graph.disconnect(outputId(graph), kBaseColor);
    graph.connect(local, 0, outputId(graph), kVertexOffset);
    CHECK_EQ(compileShaderGraph(graph).error, std::string());
  }
  // Names: not a GLSL word, not the generated prefix; one name for two different things
  for (const char *bad : {"2fast", "float", "sg_1", "a b", "gl_Color", ""}) {
    ShaderGraph graph = defaultShaderGraph();
    const int p = graph.add("parameter", glm::vec2(0.0f));
    graph.find(p)->name = bad;
    graph.connect(p, 0, outputId(graph), kAlpha);
    CHECK(!compileShaderGraph(graph).error.empty());
  }
  {
    ShaderGraph graph = defaultShaderGraph();
    const int a = graph.add("parameter", glm::vec2(0.0f));
    const int b = graph.add("texture", glm::vec2(0.0f));
    graph.find(b)->name = graph.find(a)->name;
    graph.connect(a, 0, outputId(graph), kAlpha);
    graph.connect(b, 0, outputId(graph), kBaseColor);
    CHECK(has(compileShaderGraph(graph).error, "different things"));
    // Two parameter nodes of one name and type are one
    graph.remove(b);
    const int again = graph.add("parameter", glm::vec2(0.0f));
    graph.find(again)->name = graph.find(a)->name;
    graph.connect(again, 0, outputId(graph), kEmission);
    const ShaderGraphCompile shared = compileShaderGraph(graph);
    CHECK_EQ(shared.error, std::string());
    CHECK_EQ(parseCustomShader(shared.code).params.size(), size_t(1));
  }
  // As many textures as it needs
  {
    ShaderGraph graph = defaultShaderGraph();
    int previous = graph.add("texture", glm::vec2(0.0f));
    for (int i = 0; i < 9; ++i) {
      const int t = graph.add("texture", glm::vec2(0.0f)), add = graph.add("add", glm::vec2(0.0f));
      graph.connect(previous, 0, add, 0);
      graph.connect(t, 0, add, 1);
      previous = add;
    }
    graph.connect(previous, 0, outputId(graph), kBaseColor);
    const ShaderGraphCompile compiled = compileShaderGraph(graph);
    CHECK_EQ(compiled.error, std::string());
    CHECK_EQ(parseCustomShader(compiled.code).params.size(), size_t(10));
  }
}

TEST_CASE(shader_graph_links_and_file) {
  ShaderGraph graph = defaultShaderGraph();
  const int out = outputId(graph);
  const int a = graph.add("oneMinus", glm::vec2(1.0f, 2.0f));
  const int b = graph.add("abs", glm::vec2(0.0f));
  CHECK(graph.connect(a, 0, b, 0));
  CHECK(!graph.connect(b, 0, a, 0)); // would loop
  CHECK(!graph.connect(a, 0, a, 0));
  CHECK(!graph.connect(a, 3, b, 0)); // no such output
  CHECK(graph.connect(b, 0, out, kAlpha));
  // An input takes one link: a new one replaces it
  const int c = graph.add("float", glm::vec2(0.0f));
  CHECK(graph.connect(c, 0, out, kAlpha));
  CHECK_EQ(graph.linkInto(out, kAlpha)->fromNode, c);
  // The output node stays; removing a node takes its links
  graph.remove(out);
  CHECK(graph.find(out) != nullptr);
  graph.remove(a);
  CHECK(graph.linkInto(b, 0) == nullptr);

  // The file keeps it all, and gives back the same shader
  graph.find(c)->value.x = 0.75f;
  graph.find(b)->inputs[0] = glm::vec4(-0.5f);
  graph.blend = true;
  const int param = graph.add("parameter", glm::vec2(5.0f, 6.0f));
  graph.find(param)->name = "glow";
  graph.find(param)->option = static_cast<int>(ShaderGraphParamType::Vector3);
  graph.connect(param, 0, out, kEmission);
  ShaderGraph back;
  std::string error;
  CHECK(shaderGraphFromJson(shaderGraphToJson(graph), back, error));
  CHECK_EQ(back.nodes.size(), graph.nodes.size());
  CHECK_EQ(back.links.size(), graph.links.size());
  CHECK(back.blend);
  CHECK_EQ(back.find(param)->name, std::string("glow"));
  CHECK_NEAR(back.find(param)->position, glm::vec2(5.0f, 6.0f), 1e-6f);
  CHECK_EQ(compileShaderGraph(back).code, compileShaderGraph(graph).code);
  CHECK(back.nextId > param);

  // Forgiving: an unknown node goes with its links, a missing output comes back, a link into a loop is dropped
  ShaderGraph odd;
  CHECK(
      shaderGraphFromJson(R"({"nodes":[{"id":4,"kind":"wobble"},{"id":5,"kind":"abs"},{"id":6,"kind":"abs"}],)"
                          R"("links":[{"from":[4,0],"to":[5,0]},{"from":[5,0],"to":[6,0]},{"from":[6,0],"to":[5,0]}]})",
                          odd, error));
  CHECK_EQ(odd.nodes.size(), size_t(3)); // the two abs and an output
  CHECK(outputId(odd) > 6);
  CHECK_EQ(odd.links.size(), size_t(1));
  // Values of the wrong type, and an id that leaves none for the next node
  CHECK(shaderGraphFromJson(R"({"blend":"yes","castShadows":3,"nodes":[{"id":2147483647,"kind":"abs"}]})", odd, error));
  CHECK(!odd.blend && odd.castShadows);
  CHECK(odd.add("abs", glm::vec2(0.0f)) > 0);
  CHECK(!shaderGraphFromJson("[1, 2]", odd, error));
  CHECK(isShaderGraphPath("shaders/Water.ShaderGraph.json"));
  CHECK(!isShaderGraphPath("shaders/water.json"));
}

// A material using a graph file draws what the graph says; the editor's preview text replaces it until it ends
TEST_CASE(shader_graph_file_draws_and_previews_live) {
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));

  const std::string path = tempFile("glow.shadergraph.json");
  writeFile(path, shaderGraphToJson(colorGraph(glm::vec4(1.0f, 0.0f, 0.0f, 1.0f))));
  const std::string square = tempFile("square.obj");
  writeFile(square, "v -2 -2 0\nv 2 -2 0\nv 2 2 0\nv -2 2 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
                    "f 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n");
  GameEntity plane = engine.create("Plane", Desc(square));
  plane.setShader(path);
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const CustomShader *custom = resources.findCustomShader(path);
  CHECK(custom && custom->ok);

  const std::string shot = tempFile("shot.bmp");
  auto colors = std::make_shared<std::vector<glm::vec3>>();
  steps.step(6, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [&resources, colors, shot, path] {
    colors->push_back(centerOf(shot));
    // The editor's text: green, without touching the file
    CHECK(resources.previewCustomShader(path, compileShaderGraph(colorGraph(glm::vec4(0, 1, 0, 1))).code));
    // Text that does not compile keeps the last good version and says why
    CHECK(!resources.previewCustomShader(path, "void surface(inout Surface s) { s.albedo = nothing; }"));
    CHECK(!resources.findCustomShader(path)->lastError.empty());
    CHECK(resources.previewCustomShader(path, compileShaderGraph(colorGraph(glm::vec4(0, 1, 0, 1))).code));
  });
  steps.step(1, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [&resources, colors, shot, path] {
    colors->push_back(centerOf(shot));
    resources.endShaderPreview(path); // back to the file: red
  });
  steps.step(1, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [colors, shot] {
    colors->push_back(centerOf(shot));
    CHECK_EQ(colors->size(), size_t(3));
    if (colors->size() != 3)
      return;
    const glm::vec3 red = (*colors)[0], green = (*colors)[1], redAgain = (*colors)[2];
    CHECK(red.r > 200 && red.g < 60 && red.b < 60);
    CHECK(green.g > 200 && green.r < 60 && green.b < 60);
    CHECK(redAgain.r > 200 && redAgain.g < 60);
  });
}

// In the editor: a new graph file from Create, classified as a shader; opened in the window, an edit runs in the scene
// at once without touching the file; closing without saving puts the file's version back, Save writes it
TEST_CASE(shader_graph_window_edits_live_and_saves) {
  CHECK(AssetBrowser::classify("shaders/a.shadergraph.json") == AssetBrowser::Kind::Shader);
  CHECK(AssetBrowser::classify("materials/a.mat.json") == AssetBrowser::Kind::Material);
  const std::string folder = "sg_" + std::filesystem::path(testing::tempDir("shader_graph_window")).filename().string();
  const std::string first = EditorUISystem::createShaderGraphFile(folder);
  const std::string second = EditorUISystem::createShaderGraphFile(folder);
  CHECK_EQ(first, folder + "/New Shader Graph.shadergraph.json");
  CHECK_EQ(second, folder + "/New Shader Graph 2.shadergraph.json");
  const std::string disk = EngineConfig::resolveAsset(first);
  writeFile(disk, shaderGraphToJson(colorGraph(glm::vec4(1, 0, 0, 1))));

  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
  const std::string square = tempFile("window_square.obj");
  writeFile(square, "v -2 -2 0\nv 2 -2 0\nv 2 2 0\nv -2 2 0\nvn 0 0 1\nf 1//1 2//1 3//1\nf 1//1 3//1 4//1\n");
  GameEntity plane = engine.create("Plane", Desc(square));
  plane.setShader(first);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  editor.openShaderGraph(engine, first);
  CHECK(editor.shaderGraphShown());
  CHECK(!editor.shaderGraphView().dirty());

  const std::string fileBefore = [&disk] {
    std::ifstream in(disk);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }();
  const std::string shot = tempFile("window_shot.bmp");
  auto colors = std::make_shared<std::vector<glm::vec3>>();
  steps.step(3, [&editor] {
    // The color node: red to blue
    for (ShaderGraphNode &node : editor.shaderGraphView().graph.nodes)
      if (node.kind == "color")
        node.value = glm::vec4(0, 0, 1, 1);
    CHECK(editor.shaderGraphView().dirty());
  });
  steps.step(3, [&engine, &resources, shot, first] {
    const CustomShader *custom = resources.findCustomShader(first);
    CHECK(custom && custom->preview.has_value());
    engine.captureScreenshot(shot, 0.0f, false);
  });
  steps.step(2, [&engine, &editor, colors, shot, disk, fileBefore] {
    colors->push_back(centerOf(shot));
    std::ifstream in(disk);
    CHECK_EQ(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), fileBefore);
    editor.closeShaderGraph(engine); // without saving
    CHECK(!editor.shaderGraphShown());
  });
  steps.step(2, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [&engine, &editor, &resources, colors, shot, first, folder] {
    colors->push_back(centerOf(shot));
    CHECK(!resources.findCustomShader(first)->preview.has_value());
    // Save writes the graph
    editor.openShaderGraph(engine, first);
    for (ShaderGraphNode &node : editor.shaderGraphView().graph.nodes)
      if (node.kind == "color")
        node.value = glm::vec4(0, 1, 0, 1);
    CHECK(editor.saveShaderGraph(engine));
    CHECK(!editor.shaderGraphView().dirty());
    ShaderGraph saved;
    std::string error;
    std::ifstream in(EngineConfig::resolveAsset(first));
    CHECK(shaderGraphFromJson(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), saved,
                              error));
    bool green = false;
    for (const ShaderGraphNode &node : saved.nodes)
      green = green || (node.kind == "color" && node.value == glm::vec4(0, 1, 0, 1));
    CHECK(green);
    editor.closeShaderGraph(engine);
    CHECK_EQ(colors->size(), size_t(2));
    if (colors->size() == 2) {
      CHECK((*colors)[0].b > 200 && (*colors)[0].r < 60); // the edit, live
      CHECK((*colors)[1].r > 200 && (*colors)[1].b < 60); // the file's again
    }
    std::error_code ec;
    std::filesystem::remove_all(EngineConfig::resolveAsset(folder), ec);
  });
}

// The material preview runs a custom shader's surface(): a graph that makes the surface glow blue shows a blue sphere
TEST_CASE(shader_graph_runs_in_the_material_preview) {
  const std::string path = tempFile("preview.shadergraph.json");
  writeFile(path, shaderGraphToJson(colorGraph(glm::vec4(0, 0, 1, 1))));
  const std::string square = tempFile("preview_square.obj");
  writeFile(square, "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n");
  GameEntity entity = engine.create("Holder", Desc(square));
  entity.setShader(path);
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const uint32_t material = engine.get<Model>(entity.id()).materialHandles.at(0);
  auto preview = std::make_shared<MaterialPreview>();
  steps.step(1, [preview, &resources, material] {
    preview->request(material);
    preview->update(resources);
    preview->request(material);
  });
  steps.step(1, [preview, material] {
    const gpu::Texture texture = preview->request(material);
    CHECK(texture);
    if (!texture)
      return;
    const std::vector<uint8_t> pixels = testing::texelsOf<uint8_t>(texture);
    const size_t middle = (MaterialPreview::kSize / 2 * MaterialPreview::kSize + MaterialPreview::kSize / 2) * 4;
    std::printf("preview middle %d %d %d\n", pixels[middle], pixels[middle + 1], pixels[middle + 2]);
    CHECK(pixels[middle + 2] > 180);
    CHECK(pixels[middle] < 80);
  });
}

// The example graph the engine ships compiles and runs (a Fresnel glow with a color parameter, a wave on the vertices)
TEST_CASE(shader_graph_example_compiles) {
  const std::string path = "shaders/examples/glow_wave.shadergraph.json";
  std::ifstream in(EngineConfig::resolveAsset(path));
  ShaderGraph graph;
  std::string error;
  CHECK(shaderGraphFromJson(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), graph,
                            error));
  CHECK_EQ(graph.links.size(), size_t(10));
  const ShaderGraphCompile compiled = compileShaderGraph(graph, path);
  CHECK_EQ(compiled.error, std::string());
  const CustomShaderCode code = parseCustomShader(compiled.code);
  CHECK(code.hasVertex);
  CHECK_EQ(code.params.size(), size_t(1));
  const std::string square = tempFile("example_square.obj");
  writeFile(square, "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n");
  GameEntity entity = engine.create("Example", Desc(square));
  entity.setShader(path);
  const CustomShader *custom = engine.getSystemManager().getSystem<ResourceSystem>().findCustomShader(path);
  CHECK(custom && custom->ok);
}

// Found in review: Negate of a negative number compiled to a decrement; names that are words of the language; the
// Normal node read after the Normal output was written; closing the window with a file that does not compile kept the
// preview's text running
TEST_CASE(shader_graph_review_fixes) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  // Negate of -0.5, Time through a Panner: the text the GPU gets compiles, and the graph says it moves
  ShaderGraph graph = defaultShaderGraph();
  const int out = outputId(graph);
  const int minus = graph.add("float", glm::vec2(0.0f));
  graph.find(minus)->value.x = -0.5f;
  const int negate = graph.add("negate", glm::vec2(0.0f));
  graph.connect(minus, 0, negate, 0);
  graph.connect(negate, 0, out, kAlpha);
  const int lone = graph.add("negate", glm::vec2(0.0f)); // not linked, its In -1 from the field
  graph.find(lone)->inputs[0] = glm::vec4(-1.0f);
  graph.connect(lone, 0, out, 7);
  const ShaderGraphCompile compiled = compileShaderGraph(graph);
  CHECK_EQ(compiled.error, std::string());
  CHECK(!compiled.usesTime);
  const std::string path = tempFile("review.shadergraph.json");
  writeFile(path, shaderGraphToJson(graph));
  const std::string square = tempFile("review_square.obj");
  writeFile(square, "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n");
  GameEntity entity = engine.create("Review", Desc(square));
  entity.setShader(path);
  CHECK(resources.findCustomShader(path) && resources.findCustomShader(path)->ok);
  CHECK(resources.previewCustomShader(path, compiled.code));
  const int panner = graph.add("panner", glm::vec2(0.0f));
  graph.connect(panner, 0, out, kEmission);
  CHECK(compileShaderGraph(graph).usesTime);

  // Names
  for (const char *bad : {"vec3", "Texture", "layout", "sample", "gl_x", "2d"}) {
    ShaderGraph named = defaultShaderGraph();
    const int p = named.add("parameter", glm::vec2(0.0f));
    named.find(p)->name = bad;
    named.connect(p, 0, outputId(named), kAlpha);
    CHECK(!compileShaderGraph(named).error.empty());
  }

  // The Normal node is the material's normal, also for what is written after the Normal output
  ShaderGraph normals = defaultShaderGraph();
  const int n = normals.add("normal", glm::vec2(0.0f));
  const int split = normals.add("split", glm::vec2(0.0f));
  normals.connect(n, 0, split, 0);
  normals.connect(n, 0, outputId(normals), kNormal);
  normals.connect(split, 0, outputId(normals), kAlphaClip);
  const std::string normalCode = compileShaderGraph(normals).code;
  CHECK(has(normalCode, "vec3 sg_" + std::to_string(n) + " = s.normal;"));
  CHECK(normalCode.find("vec3 sg_" + std::to_string(n)) < normalCode.find("s.normal = normalize"));

  // A label with a line break stays in the comment
  CHECK(!has(compileShaderGraph(defaultShaderGraph(), "a\nvoid x").code, "\nvoid x"));

  // The file broken, then the preview ends: its materials use the standard shader, not the preview's text
  writeFile(path, "{ not json");
  resources.endShaderPreview(path);
  CHECK(!resources.findCustomShader(path)->ok);
  CHECK(!resources.findCustomShader(path)->preview.has_value());
}

// The hand-written example shaders run in the material preview too, not only graphs
TEST_CASE(material_preview_runs_the_example_glsl_shaders) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const std::string square = tempFile("glsl_square.obj");
  writeFile(square, "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n");
  const std::vector<std::string> shaders = {"shaders/examples/dissolve.glsl", "shaders/examples/glass.glsl",
                                            "shaders/examples/hologram.glsl", "shaders/examples/water.glsl"};
  auto materials = std::make_shared<std::vector<uint32_t>>();
  for (size_t i = 0; i < shaders.size(); ++i) {
    GameEntity entity = engine.create("Glsl" + std::to_string(i), Desc(square).at(float(i) * 3.0f, 0, 0));
    entity.setShader(shaders[i]);
    materials->push_back(engine.get<Model>(entity.id()).materialHandles.at(0));
  }
  auto preview = std::make_shared<MaterialPreview>();
  steps.step(1, [preview, &resources, materials] {
    for (uint32_t material : *materials)
      preview->request(material);
    preview->update(resources, 8);
  });
  steps.step(1, [preview, shaders] {
    for (const std::string &shader : shaders) {
      std::printf("%s in the preview: %s\n", shader.c_str(), preview->runsCustomShader(shader) ? "runs" : "plain");
      CHECK(preview->runsCustomShader(shader));
    }
  });
}
