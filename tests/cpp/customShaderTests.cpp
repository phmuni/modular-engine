// Custom surface shaders: the file format (no GPU), setting a shader on one part or all of them without touching other
// entities of the same model, parameters, files that do not compile, reloading an edited file, and scenes and prefabs
// keeping the shader and its values.

#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/material.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>

namespace {
const char *const kDissolve = "shaders/examples/dissolve.glsl";
const char *const kWater = "shaders/examples/water.glsl";

// A shader file with a float, a vec3 colour, a vec2, a vec4 and a texture, for the parameter tests
const char *const kParamShader = R"(
struct Params {
    float strength;
    vec3 tintColor;
    vec2 scroll;
    vec4 extra;
    Texture maskTexture;
    // float commentedOut;
};
const Params defaults = Params(2.5, vec3(0.1, 0.2, 0.3), vec2(1.0, 2.0), vec4(0.0), white);
void surface(inout Surface s) {
    s.albedo *= params.tintColor * params.strength +
                texture(params.maskTexture, s.uv + params.scroll * time).rgb + params.extra.rgb;
}
)";

void writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}

// A model file of two parts (two materials), since the engine's own models have one
std::string twoPartModel(const std::string &name) {
  const std::string dir = testing::tempDir(name);
  writeFile(dir + "/two.mtl", "newmtl red\nKd 1 0 0\nnewmtl blue\nKd 0 0 1\n");
  writeFile(dir + "/two.obj", "mtllib two.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\nvn 0 0 1\n"
                              "o first\nusemtl red\nf 1//1 2//1 3//1\no second\nusemtl blue\nf 4//1 5//1 6//1\n");
  return dir + "/two.obj";
}

// A file edited just now can carry the same time as the one it replaced; move it on so a reload sees the change
void touchLater(const std::string &path) {
  std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
}

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

uint32_t materialOf(Engine &engine, const GameEntity &entity, size_t part) {
  return engine.get<Model>(entity.id()).materialHandles.at(part);
}

uint32_t surfaceOf(Engine &engine, const GameEntity &entity, size_t part) {
  return resourcesOf(engine).getMaterial(materialOf(engine, entity, part)).getSurface();
}
} // namespace

TEST_CASE(custom_shader_file_format) {
  const CustomShaderCode code = parseCustomShader(kParamShader);
  CHECK(code.error.empty());
  CHECK(code.hasSurface);
  CHECK(!code.hasVertex);
  CHECK(!code.blend);
  CHECK(code.castsShadow);
  CHECK_EQ(code.params.size(), size_t(5)); // the commented-out one is not a parameter
  CHECK_EQ(code.params[0].name, std::string("strength"));
  CHECK(code.params[0].type == ShaderParamType::Float);
  CHECK_NEAR(code.params[0].defaultValue.x, 2.5f, 1e-6f);
  CHECK(code.params[1].type == ShaderParamType::Vec3);
  CHECK_NEAR(glm::vec3(code.params[1].defaultValue), glm::vec3(0.1f, 0.2f, 0.3f), 1e-6f);
  CHECK(code.params[2].type == ShaderParamType::Vec2);
  CHECK_NEAR(code.params[2].defaultValue.y, 2.0f, 1e-6f);
  CHECK(code.params[3].type == ShaderParamType::Vec4);
  CHECK(code.params[4].type == ShaderParamType::Texture);
  // Where the GPU reads them: one after another, nothing between
  CHECK_EQ(code.params[1].offset, size_t(4));
  CHECK_EQ(code.params[4].offset, size_t(40));
  CHECK_EQ(code.paramsBytes, size_t(44));
  CHECK(code.fragmentStage.find("surface") != std::string::npos);

  // Each stage only gets its own function; the shared part (parameters, helpers) goes to both
  const CustomShaderCode both = parseCustomShader(
      "#pragma blend\n#pragma noshadow\nstruct Params { float a; };\nfloat helper(float x) { return x * params.a; }\n"
      "void vertex(inout VertexData v) { v.position.y += helper(1.0); }\n"
      "void surface(inout Surface s) { if (s.alpha > 0.5) { s.alpha = 1.0; } }\n");
  CHECK(both.error.empty());
  CHECK(both.hasSurface && both.hasVertex && both.blend && !both.castsShadow);
  CHECK(both.fragmentStage.find("void vertex") == std::string::npos);
  CHECK(both.fragmentStage.find("void surface") != std::string::npos);
  CHECK(both.vertexStage.find("void surface") == std::string::npos);
  CHECK(both.vertexStage.find("void vertex") != std::string::npos);
  CHECK(both.vertexStage.find("helper") != std::string::npos);
  // Line numbers in compile errors stay those of the file
  CHECK_EQ(std::count(both.fragmentStage.begin(), both.fragmentStage.end(), '\n'), std::ptrdiff_t(6));

  // `#pragma refracts` is about what surface() writes, and asks for the picture behind even if it names no refraction
  const CustomShaderCode glass =
      parseCustomShader("#pragma blend\n#pragma refracts\nvoid surface(inout Surface s) {}\n");
  CHECK(glass.error.empty() && glass.refracts && glass.usesRefraction);
  CHECK(!both.refracts);
  CHECK(!parseCustomShader("#pragma refracts\nvoid vertex(inout VertexData v) {}\n").refracts);
  CHECK(!parseCustomShader("// #pragma refracts\nvoid surface(inout Surface s) { s.refraction = 0.1; }\n").refracts);

  CHECK(!parseCustomShader("float nothing() { return 1.0; }").error.empty());
  CHECK(!parseCustomShader("").error.empty());

  // Values: a number fills a vector, a texture is a path
  CHECK(shaderValueFits(ShaderValue(1.0f), ShaderParamType::Vec3));
  CHECK(!shaderValueFits(ShaderValue(glm::vec2(1, 2)), ShaderParamType::Vec3));
  CHECK(!shaderValueFits(ShaderValue(std::string("a.png")), ShaderParamType::Float));
  CHECK(shaderValueFits(ShaderValue(std::string("a.png")), ShaderParamType::Texture));
  CHECK_NEAR(std::get<glm::vec3>(shaderValueAs(ShaderValue(0.5f), ShaderParamType::Vec3)), glm::vec3(0.5f), 1e-6f);
}

// The file is read by hand-written scanners (libstdc++'s std::regex recursed per character and overflowed the stack on
// a long initializer): what counts as a word, a pragma, a hook and a call, and a huge file read without trouble
TEST_CASE(custom_shader_file_scanning) {
  const CustomShaderCode code =
      parseCustomShader("struct\tParams{vec2  offset;\n float a , b;/* float commented; */ Texture tex; }\n;\n"
                        "struct ParamsOfMine { mat4 other; };\n" // not the word `Params`
                        "const Params defaults=Params ( vec2(0.5,\n 0.25), 1.0, -2e1, white ) ;\n"
                        "\t # \tpragma\t blend\n"
                        "#pragmanoshadow\n"                 // no space: not the pragma
                        "float x = 1.0; #pragma noshadow\n" // not at the start of a line
                        "void surfaceHelper(inout Surface s) {}\n"
                        "void\n  surface  (inout Surface s) { s.alpha = 1.0; }\n");
  CHECK_EQ(code.error, std::string());
  CHECK(code.hasSurface && !code.hasVertex);
  CHECK(code.blend);
  CHECK(code.castsShadow);
  CHECK(!code.cutout); // blending is never a cutout
  CHECK_EQ(code.params.size(), size_t(4));
  if (code.params.size() == 4) {
    CHECK_EQ(code.params[0].name, std::string("offset"));
    CHECK_NEAR(glm::vec2(code.params[0].defaultValue), glm::vec2(0.5f, 0.25f), 1e-6f);
    CHECK_EQ(code.params[1].name, std::string("a"));
    CHECK_NEAR(code.params[1].defaultValue.x, 1.0f, 1e-6f);
    CHECK_EQ(code.params[2].name, std::string("b"));
    CHECK_NEAR(code.params[2].defaultValue.x, -20.0f, 1e-6f);
    CHECK_EQ(code.params[3].name, std::string("tex"));
  }
  // Both stages have the variable the functions read, once
  for (const std::string *stage : {&code.vertexStage, &code.fragmentStage}) {
    CHECK(stage->find("Params params;") != std::string::npos);
    CHECK_EQ(stage->find("Params params;"), stage->rfind("Params params;"));
  }

  // What is wrong with the parameters is said, not left to the compiler
  const std::string hook = "void surface(inout Surface s) {}\n";
  for (const char *wrong :
       {"struct Params { mat4 m; };\n", "struct Params { };\n", "struct Params { float a\n",
        "struct Params { float 2a b; };\n", "const Params defaults = Params(1.0);\n",
        "struct Params { float a; };\nconst Params defaults = Params(1.0, 2.0);\n", "struct Params { float a[3]; };\n",
        // Values that the engine would not read as the shader does
        "struct Params { float a; };\nParams defaults = Params(1.0);\n",
        "struct Params { float a; };\nconst Params defaults = Params(2.0 * 3.0);\n",
        "struct Params { float a; };\nconst Params defaults = Params(kHalf);\n",
        "struct Params { vec3 a; };\nconst Params defaults = Params(vec3(1.0 / 3.0));\n",
        "struct Params { vec3 a; };\nconst Params defaults = Params(vec3(1.0, 2.0));\n",
        "struct Params { vec3 a; };\nconst Params defaults = Params(1.0);\n",
        "struct Params { Texture a; };\nconst Params defaults = Params(black);\n"})
    CHECK(!parseCustomShader(wrong + hook).error.empty());
  CHECK_EQ(parseCustomShader(hook).paramsBytes, size_t(0));

  // The real hook, not the helper whose name starts the same: its body is what the vertex stage loses
  CHECK(code.vertexStage.find("s.alpha = 1.0") == std::string::npos);
  CHECK(code.vertexStage.find("surfaceHelper") != std::string::npos);

  CHECK(parseCustomShader("void surface(inout Surface s) { cutBelow (0.5); }").cutout);
  CHECK(!parseCustomShader("void surface(inout Surface s) { mycutBelow(0.5); }").cutout);
  CHECK(!parseCustomShader("void surface(inout Surface s) { // cutBelow(0.5);\n}").cutout);
  CHECK(!parseCustomShader("voidsurface(inout Surface s) {}").hasSurface);
  CHECK(!parseCustomShader("void surfaces(inout Surface s) {}").hasSurface);

  // Numbers as GLSL has them; one fills a vector
  const CustomShaderCode plain = parseCustomShader(
      "struct Params { float a, b; vec3 c; };\nconst Params defaults = Params(1, .5f, vec3( -2.0 ));\n" + hook);
  CHECK_EQ(plain.error, std::string());
  if (plain.params.size() == 3) {
    CHECK_NEAR(plain.params[1].defaultValue.x, 0.5f, 1e-6f);
    CHECK_NEAR(glm::vec3(plain.params[2].defaultValue), glm::vec3(-2.0f), 1e-6f);
  }

  // A 4 MB initializer and a long function: read, not a crash
  std::string huge = "struct Params { vec4 big; };\nconst Params defaults = Params(vec4(1.";
  huge.append(4 << 20, '0');
  huge += ", 3.0, 4.0, 5.0));\nvoid surface(inout Surface s) {\n";
  for (int i = 0; i < 100000; ++i)
    huge += "  s.alpha = s.alpha * 1.0;\n";
  huge += "}\n";
  const CustomShaderCode big = parseCustomShader(huge);
  CHECK(big.error.empty());
  CHECK(big.hasSurface);
  CHECK_EQ(big.params.size(), size_t(1));
  if (!big.params.empty())
    CHECK_NEAR(big.params[0].defaultValue.x, 1.0f, 1e-6f);
}

TEST_CASE(custom_shader_per_part_and_per_entity) {
  const std::string model = twoPartModel("shader_parts");
  GameEntity a = engine.create("A", Desc(model).at(0, 0, 0));
  GameEntity b = engine.create("B", Desc(model).at(3, 0, 0));
  const size_t parts = engine.get<Model>(a.id()).materialHandles.size();
  CHECK(parts >= 2);
  auto &resources = resourcesOf(engine);
  static constexpr uint32_t standard = 0;
  CHECK_EQ(a.shader(), std::string());
  CHECK_EQ(surfaceOf(engine, a, 0), standard);

  // One part: only that part of that entity
  a.setShader(kDissolve, 0);
  CHECK_EQ(a.shader(0), std::string(kDissolve));
  CHECK_EQ(a.shader(1), std::string());
  CHECK_EQ(a.shader(), std::string(kDissolve)); // the first part by default
  CHECK(surfaceOf(engine, a, 0) != standard);
  CHECK_EQ(surfaceOf(engine, a, 1), standard);
  CHECK_EQ(b.shader(0), std::string());
  CHECK_EQ(surfaceOf(engine, b, 0), standard);
  CHECK(materialOf(engine, a, 0) != materialOf(engine, b, 0));

  // Every part
  b.setShader(kDissolve);
  for (size_t part = 0; part < parts; ++part) {
    CHECK_EQ(b.shader(static_cast<int>(part)), std::string(kDissolve));
    CHECK(surfaceOf(engine, b, part) != standard);
  }
  CHECK_EQ(surfaceOf(engine, a, 0), surfaceOf(engine, b, 0)); // one set of shaders for the file
  CHECK_EQ(resources.customShader(surfaceOf(engine, a, 0))->path, std::string(kDissolve));
  CHECK(resources.customShader(standard) == nullptr);

  // Parameters belong to the part, not to the entities sharing the file
  a.setShaderParam("dissolve", 0.9f, 0);
  b.setShaderParam("dissolve", 0.1f);
  CHECK_NEAR(std::get<float>(*a.shaderParam("dissolve", 0)), 0.9f, 1e-6f);
  CHECK_NEAR(std::get<float>(*b.shaderParam("dissolve", 0)), 0.1f, 1e-6f);

  // Back to the standard shader, for one part and for all
  a.setShader("", 0);
  CHECK_EQ(a.shader(0), std::string());
  CHECK_EQ(surfaceOf(engine, a, 0), standard);
  CHECK(!a.shaderParam("dissolve", 0).has_value());
  b.setShader("");
  for (size_t part = 0; part < parts; ++part)
    CHECK_EQ(surfaceOf(engine, b, part), standard);

  // A part that does not exist, and a handle without a model, do nothing
  a.setShader(kDissolve, static_cast<int>(parts) + 5);
  CHECK_EQ(a.shader(static_cast<int>(parts) + 5), std::string());
  GameEntity empty = engine.create("Empty", Desc());
  empty.setShader(kDissolve);
  CHECK_EQ(empty.shader(), std::string());

  // Frames with the shader in use (instancing, batches) go by without trouble
  a.setShader(kDissolve);
  steps.step(3, [a]() { CHECK(a.valid()); });
}

TEST_CASE(custom_shader_params) {
  const std::string file = testing::tempDir("shader_params") + "/params.glsl";
  writeFile(file, kParamShader);
  GameEntity e = engine.create("E", Desc("box"));
  e.setShader(file);
  CHECK_EQ(e.shader(), file);
  CHECK(resourcesOf(engine).findCustomShader(file)->ok);

  // The file's defaults until set
  CHECK_NEAR(std::get<float>(*e.shaderParam("strength")), 2.5f, 1e-6f);
  CHECK_NEAR(std::get<glm::vec3>(*e.shaderParam("tintColor")), glm::vec3(0.1f, 0.2f, 0.3f), 1e-6f);
  const auto maskTexture = e.shaderParam("maskTexture");
  CHECK(maskTexture.has_value());
  CHECK_EQ(std::get<std::string>(*maskTexture), std::string());
  CHECK(!e.shaderParam("nothing").has_value());

  // Each kind round-trips
  e.setShaderParam("strength", 4.0f);
  e.setShaderParam("tintColor", glm::vec3(1, 0.5f, 0.25f));
  e.setShaderParam("scroll", glm::vec2(3, 4));
  e.setShaderParam("extra", glm::vec4(1, 2, 3, 4));
  e.setShaderParam("maskTexture", std::string("textures/bumps_normal.png"));
  CHECK_NEAR(std::get<float>(*e.shaderParam("strength")), 4.0f, 1e-6f);
  CHECK_NEAR(std::get<glm::vec3>(*e.shaderParam("tintColor")), glm::vec3(1, 0.5f, 0.25f), 1e-6f);
  CHECK_NEAR(std::get<glm::vec2>(*e.shaderParam("scroll")), glm::vec2(3, 4), 1e-6f);
  CHECK_NEAR(std::get<glm::vec4>(*e.shaderParam("extra")).w, 4.0f, 1e-6f);
  const auto setTexture = e.shaderParam("maskTexture");
  CHECK_EQ(std::get<std::string>(*setTexture), std::string("textures/bumps_normal.png"));
  const Material &material = resourcesOf(engine).getMaterial(materialOf(engine, e, 0));
  CHECK(bool(material.getShaderParams().at("maskTexture").texture));

  // A number fills a vector; a wrong kind of value, or a name the shader does not have, changes nothing
  e.setShaderParam("tintColor", 0.5f);
  CHECK_NEAR(std::get<glm::vec3>(*e.shaderParam("tintColor")), glm::vec3(0.5f), 1e-6f);
  e.setShaderParam("strength", glm::vec3(1, 2, 3));
  CHECK_NEAR(std::get<float>(*e.shaderParam("strength")), 4.0f, 1e-6f);
  e.setShaderParam("strength", std::string("a.png"));
  CHECK_NEAR(std::get<float>(*e.shaderParam("strength")), 4.0f, 1e-6f);
  e.setShaderParam("nothing", 1.0f);
  CHECK(!e.shaderParam("nothing").has_value());

  // Without a custom shader there is nothing to set
  GameEntity plain = engine.create("Plain", Desc("box"));
  plain.setShaderParam("strength", 4.0f);
  CHECK(!plain.shaderParam("strength").has_value());

  steps.step(3, [e]() { CHECK(e.valid()); });
}

TEST_CASE(custom_shader_that_does_not_compile_falls_back) {
  const std::string dir = testing::tempDir("shader_broken");
  const std::string broken = dir + "/broken.glsl";
  const std::string noFunction = dir + "/nothing.glsl";
  const std::string fixable = dir + "/fixable.glsl";
  writeFile(broken, "void surface(inout Surface s) { s.albedo = vec3(; }\n");
  writeFile(noFunction, "struct Params { float a; };\n");
  writeFile(fixable, "struct Params { float amount; };\nconst Params defaults = Params(1.0);\n"
                     "void surface(inout Surface s) { s.albedo = vec3(nonsense); }\n");

  auto &resources = resourcesOf(engine);
  static constexpr uint32_t standard = 0;
  GameEntity a = engine.create("A", Desc("box"));
  GameEntity b = engine.create("B", Desc("box"));
  GameEntity c = engine.create("C", Desc("box"));
  GameEntity missing = engine.create("Missing", Desc("box"));
  a.setShader(broken);
  b.setShader(noFunction);
  c.setShader(fixable);
  missing.setShader(dir + "/absent.glsl");

  // Each keeps drawing with the standard shader, and remembers what it was asked for
  for (GameEntity *e : {&a, &b, &c, &missing}) {
    CHECK_EQ(surfaceOf(engine, *e, 0), standard);
    CHECK(!resources.findCustomShader(e->shader())->ok);
  }
  CHECK_EQ(a.shader(), broken);
  // Values can still be stored for a shader that cannot be checked yet
  c.setShaderParam("amount", 3.0f);
  CHECK_NEAR(std::get<float>(*c.shaderParam("amount")), 3.0f, 1e-6f);

  // The engine goes on: frames pass, and the file fixed on disk takes over when it is read again
  steps.step(3, [&engine, c, fixable]() {
    CHECK(c.valid());
    writeFile(fixable, "struct Params { float amount; };\nconst Params defaults = Params(1.0);\n"
                       "void surface(inout Surface s) { s.albedo *= params.amount; }\n");
    touchLater(fixable);
    CHECK(resourcesOf(engine).reloadChangedShaders());
    CHECK(surfaceOf(engine, c, 0) != standard);
    CHECK(resourcesOf(engine).customShader(surfaceOf(engine, c, 0)) != nullptr);
    CHECK_NEAR(std::get<float>(*c.shaderParam("amount")), 3.0f, 1e-6f); // the value kept through the failure
  });

  // An edit that breaks it again keeps the last working program
  steps.step(2, [&engine, c, fixable]() {
    const uint32_t working = surfaceOf(engine, c, 0);
    writeFile(fixable, "void surface(inout Surface s) { oops }\n");
    touchLater(fixable);
    resourcesOf(engine).reloadChangedShaders();
    CHECK_EQ(surfaceOf(engine, c, 0), working);
    CHECK(resourcesOf(engine).findCustomShader(fixable)->ok);
  });
  steps.step(3, [c]() { CHECK(c.valid()); });
}

TEST_CASE(custom_shader_alpha_modes) {
  // `#pragma blend` makes the part blend (the transparent pass); the example water does, dissolve does not
  GameEntity water = engine.create("Water", Desc("box"));
  GameEntity dissolve = engine.create("Dissolve", Desc("box"));
  water.setShader(kWater);
  dissolve.setShader(kDissolve);
  auto &resources = resourcesOf(engine);
  CHECK(resources.getMaterial(materialOf(engine, water, 0)).getAlphaMode() == AlphaMode::Blend);
  CHECK(resources.getMaterial(materialOf(engine, dissolve, 0)).getAlphaMode() == AlphaMode::Opaque);
  CHECK(resources.hasBlendMaterials());
  CHECK(!resources.findCustomShader(kWater)->code.castsShadow);
  water.setShader("");
  CHECK(resources.getMaterial(materialOf(engine, water, 0)).getAlphaMode() == AlphaMode::Opaque);
  water.setShader(kWater);
  steps.step(3, [water]() { CHECK(water.valid()); });
}

TEST_CASE(custom_shader_scene_round_trip) {
  const std::string file = testing::tempDir("shader_scene") + "/scene.json";
  const std::string model = twoPartModel("shader_scene_model");
  GameEntity a = engine.create("A", Desc(model).at(0, 0, 0));
  GameEntity b = engine.create("B", Desc(model).at(3, 0, 0));
  GameEntity plain = engine.create("Plain", Desc("box").at(6, 0, 0));
  a.setShader(kDissolve, 0);
  a.setShaderParam("dissolve", 0.7f, 0);
  a.setShaderParam("edgeColor", glm::vec3(0.1f, 0.2f, 0.3f), 0);
  b.setShader(kWater);
  b.setShaderParam("waveHeight", 0.4f);
  CHECK(testing::saveWholeScene(engine, file));

  a.destroy();
  b.destroy();
  plain.destroy();
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    GameEntity a = engine.find("A");
    GameEntity b = engine.find("B");
    GameEntity plain = engine.find("Plain");
    CHECK(a.valid() && b.valid() && plain.valid());
    CHECK_EQ(a.shader(0), std::string(kDissolve));
    CHECK_EQ(a.shader(1), std::string()); // only the part that had it
    CHECK_NEAR(std::get<float>(*a.shaderParam("dissolve", 0)), 0.7f, 1e-5f);
    CHECK_NEAR(std::get<glm::vec3>(*a.shaderParam("edgeColor", 0)), glm::vec3(0.1f, 0.2f, 0.3f), 1e-5f);
    CHECK_NEAR(std::get<float>(*a.shaderParam("noiseScale", 0)), 5.0f, 1e-5f); // not set: the file's default
    const size_t parts = engine.get<Model>(b.id()).materialHandles.size();
    for (size_t part = 0; part < parts; ++part)
      CHECK_EQ(b.shader(static_cast<int>(part)), std::string(kWater));
    CHECK_NEAR(std::get<float>(*b.shaderParam("waveHeight")), 0.4f, 1e-5f);
    CHECK_EQ(plain.shader(), std::string());
  });
}

TEST_CASE(custom_shader_prefab_overrides) {
  const std::string dir = testing::tempDir("shader_prefab");
  const std::string prefab = dir + "/statue.json";
  const std::string scene = dir + "/scene.json";

  GameEntity statue = engine.create("Statue", Desc("box"));
  statue.setShader(kDissolve);
  statue.setShaderParam("dissolve", 0.3f);
  auto &serializer = engine.getSceneSerializer();
  CHECK(serializer.applyInstance(statue.id(), prefab));
  statue.destroy();

  const Entity first = serializer.instantiate(prefab)[0];
  const Entity second = serializer.instantiate(prefab)[0];
  engine.get<Transform>(second).position = glm::vec3(4, 0, 0);
  GameEntity one(engine, first), two(engine, second);
  CHECK_EQ(one.shader(), std::string(kDissolve));
  CHECK_NEAR(std::get<float>(*one.shaderParam("dissolve")), 0.3f, 1e-5f);
  CHECK(serializer.instanceOverrides(first).empty());

  // An instance changes the value: an override, which the other instance does not share
  two.setShaderParam("dissolve", 0.8f);
  CHECK(!serializer.instanceOverrides(second).empty());
  CHECK(serializer.instanceOverrides(first).empty());

  // Overrides survive a scene save and load, and the other instance still follows the prefab
  CHECK(testing::saveWholeScene(engine, scene));
  engine.loadScene(scene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    std::vector<GameEntity> found;
    engine.getComponentManager().forEachComponent<Model>(
        [&](Entity entity, Model &) { found.emplace_back(engine, entity); });
    CHECK_EQ(found.size(), size_t(2));
    float low = 1.0f, high = 0.0f;
    for (GameEntity &e : found) {
      CHECK_EQ(e.shader(), std::string(kDissolve));
      const float value = std::get<float>(*e.shaderParam("dissolve"));
      low = std::min(low, value);
      high = std::max(high, value);
    }
    CHECK_NEAR(low, 0.3f, 1e-5f);
    CHECK_NEAR(high, 0.8f, 1e-5f);
  });
}

// Shadows follow vertex() and what surface() cuts away: with shaders of the file's own, which only a file that moves or
// cuts something has, and `#pragma noshadow` keeps out of the shadows
TEST_CASE(custom_shader_shadows) {
  const std::string dir = testing::tempDir("shader_shadow");
  const std::string plain = dir + "/plain.glsl";
  const std::string vertexOnly = dir + "/vertex_only.glsl";
  writeFile(plain, "void surface(inout Surface s) { s.albedo = vec3(1.0, 0.0, 0.0); }\n");
  writeFile(vertexOnly, "void vertex(inout VertexData v) { v.position.y += 0.5 * sin(time + v.position.x); }\n");

  GameEntity dissolve = engine.create("Dissolve", Desc("box"));
  GameEntity water = engine.create("Water", Desc("box"));
  GameEntity red = engine.create("Plain", Desc("box"));
  GameEntity moved = engine.create("Moved", Desc("box"));
  dissolve.setShader(kDissolve);
  water.setShader(kWater);
  red.setShader(plain);
  moved.setShader(vertexOnly);

  auto &resources = resourcesOf(engine);
  const Shader &standard = resources.surfaceShader(0, SurfacePass::Depth);
  const auto hasOwn = [&](const GameEntity &entity) {
    const Shader &depth = resources.surfaceShader(surfaceOf(engine, entity, 0), SurfacePass::Depth);
    CHECK(depth.isValid());
    return &depth != &standard;
  };
  CHECK(hasOwn(dissolve));
  CHECK(hasOwn(moved));
  CHECK(!hasOwn(red)); // the shadow of a red box is a box's
  CHECK(resources.findCustomShader(kDissolve)->code.castsShadow);
  CHECK(!resources.findCustomShader(kWater)->code.castsShadow);

  // Frames with shadow passes over all of them go by without trouble
  steps.step(5, [dissolve, moved]() {
    CHECK(dissolve.valid());
    CHECK(moved.valid());
  });
}
