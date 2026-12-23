// Textures, buffers, frames and the shader compiler

#include "gpu/owned.h"
#include "gpuTests.h"
#include <type_traits>

using namespace gpuTests;

namespace {

const Color kRed{255, 0, 0, 255}, kGreen{0, 255, 0, 255}, kBlue{0, 0, 255, 255};
const uint32_t kRedBytes = 0xFF0000FFu, kGreenBytes = 0xFF00FF00u, kBlueBytes = 0xFFFF0000u;

// Draws a texture over a whole target, through the shader table
struct Reader {
  gpu::Shader vertex = shader(gpu::Stage::Vertex, R"(
layout(location = 0) out vec2 uv;
void main() {
  uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
  gl_Position = vec4(uv * 2 - 1, 0, 1);
})");
  gpu::Shader fragment;
  gpu::Texture picture = target(4, 4);
  explicit Reader(const std::string &read)
      : fragment(shader(gpu::Stage::Fragment, "#include \"textures.glsl\"\n"
                                              "layout(push_constant, scalar) uniform Push { Texture image; } push;\n"
                                              "layout(location = 0) in vec2 uv;\n"
                                              "layout(location = 0) out vec4 color;\n"
                                              "void main() { color = " +
                                                  read + "; }")) {}
  ~Reader() {
    gpu::destroy(vertex);
    gpu::destroy(fragment);
    gpu::destroy(picture);
  }
  void draw(gpu::Texture texture) {
    gpu::PipelineDesc desc;
    desc.vertex = vertex;
    desc.fragment = fragment;
    desc.colors = {gpu::Format::RGBA8};
    gpu::beginPass({{{picture}}, {}, "read"});
    gpu::setPipeline(gpu::pipeline(desc));
    gpu::push(texture);
    gpu::draw(3);
    gpu::endPass();
  }
  Color read(gpu::Texture texture) {
    draw(texture);
    return pixel(picture, 1, 1);
  }
};

std::vector<uint32_t> filled(int width, int height, uint32_t color) {
  return std::vector<uint32_t>(static_cast<size_t>(width) * height, color);
}

void uploadColor(gpu::Texture texture, int size, uint32_t color, int level = 0, int layer = 0) {
  const std::vector<uint32_t> pixels = filled(size, size, color);
  gpu::upload(texture, pixels.data(), pixels.size() * 4, level, layer);
}

} // namespace

GPU_TEST(uploads_fill_rows_levels_and_layers) {
  gpu::TextureDesc desc;
  desc.width = desc.height = 4;
  desc.levels = 3;
  desc.kind = gpu::TextureKind::Array;
  desc.layers = 2;
  gpu::Texture texture = gpu::createTexture(desc);
  uploadColor(texture, 4, kRedBytes, 0, 0);
  uploadColor(texture, 4, kGreenBytes, 0, 1);
  uploadColor(texture, 1, kBlueBytes, 2, 1);
  const std::vector<uint32_t> row = filled(4, 1, kBlueBytes);
  gpu::upload(texture, row.data(), 16, 0, 0, 2, 1); // over the third row, in the same frame
  CHECK_EQ(pixel(texture, 0, 1), kRed);
  CHECK_EQ(pixel(texture, 0, 2), kBlue);
  CHECK_EQ(pixel(texture, 0, 3), kRed);
  CHECK_EQ(pixel(texture, 0, 0, 0, 1), kGreen);
  CHECK_EQ(pixel(texture, 0, 0, 2, 1), kBlue);
  gpu::destroy(texture);
  CHECK(!texture);
}

GPU_TEST(uploads_larger_than_a_block_of_frame_memory) {
  gpu::Texture texture = target(1500, 1500);
  std::vector<uint32_t> pixels = filled(1500, 1500, kRedBytes);
  pixels.back() = kGreenBytes;
  gpu::upload(texture, pixels.data(), pixels.size() * 4);
  CHECK_EQ(pixel(texture, 1499, 1499), kGreen);
  CHECK_EQ(pixel(texture, 1498, 1499), kRed);
  gpu::destroy(texture);
}

GPU_TEST(every_kind_of_texture_is_read_from_the_table) {
  const auto check = [](gpu::TextureKind kind, int layers, int slices, const char *read) {
    gpu::TextureDesc desc;
    desc.kind = kind;
    desc.width = desc.height = 2;
    desc.layers = layers;
    desc.sampling = {gpu::Filter::Nearest, gpu::Filter::Nearest, gpu::Wrap::Clamp};
    gpu::Texture texture = gpu::createTexture(desc);
    for (int slice = 0; slice < slices; ++slice)
      uploadColor(texture, 2, slice == slices - 1 ? kGreenBytes : kRedBytes, 0, slice);
    Reader reader(read);
    CHECK_EQ(reader.read(texture), kGreen);
    gpu::destroy(texture);
  };
  check(gpu::TextureKind::Flat, 1, 1, "texture(push.image, uv)");
  check(gpu::TextureKind::Array, 3, 3, "texture(sampler2DArrayOf(push.image), vec3(uv, 2))");
  check(gpu::TextureKind::Cube, 1, 6, "texture(samplerCubeOf(push.image), vec3(0, 0, -1))");
  check(gpu::TextureKind::CubeArray, 2, 12, "texture(samplerCubeArrayOf(push.image), vec4(0, 0, -1, 1))");
  check(gpu::TextureKind::Volume, 4, 4, "texture(sampler3DOf(push.image), vec3(uv, 1))");
}

GPU_TEST(shadow_samplers_compare) {
  gpu::TextureDesc desc;
  desc.kind = gpu::TextureKind::Array;
  desc.layers = 2;
  desc.width = desc.height = 4;
  desc.format = gpu::Format::Depth;
  desc.target = true;
  desc.sampling = {gpu::Filter::Linear, gpu::Filter::Nearest, gpu::Wrap::White, true};
  desc.name = "shadow";
  gpu::Texture shadow = gpu::createTexture(desc);
  gpu::beginPass({{}, {shadow, 1, 0, gpu::Load::Clear, glm::vec4(0.5f)}, "shadow"});
  gpu::endPass();
  const auto lit = [&](const char *where) {
    Reader reader("vec4(texture(sampler2DArrayShadowOf(push.image), " + std::string(where) + "))");
    return reader.read(shadow).r;
  };
  CHECK_EQ(lit("vec4(0.5, 0.5, 1, 0.4)"), 255);
  CHECK_EQ(lit("vec4(0.5, 0.5, 1, 0.6)"), 0);
  CHECK_EQ(lit("vec4(0.5, 0.5, 0, 0.6)"), 255); // the other layer: a target starts at 1
  CHECK_EQ(lit("vec4(2.5, 0.5, 1, 0.6)"), 255); // past the edge
  gpu::destroy(shadow);
}

GPU_TEST(mipmaps_of_uploads_and_of_what_was_drawn) {
  for (const bool drawn : {false, true}) {
    gpu::TextureDesc desc;
    desc.width = desc.height = 4;
    desc.levels = 3;
    desc.target = drawn;
    gpu::Texture texture = gpu::createTexture(desc);
    if (drawn) {
      gpu::beginPass({{{texture, 0, 0, gpu::Load::Clear, {1, 0, 0, 1}}}, {}, "test"});
      gpu::endPass();
    } else {
      uploadColor(texture, 4, kRedBytes);
    }
    gpu::generateMipmaps(texture);
    CHECK_EQ(pixel(texture, 0, 0, 1), kRed);
    CHECK_EQ(pixel(texture, 0, 0, 2), kRed);
    gpu::destroy(texture);
  }
}

// A texture that shows its small levels while the large ones load, with frames on the GPU that still read the old ones
GPU_TEST(the_first_level_changes_between_frames) {
  gpu::TextureDesc desc;
  desc.width = desc.height = 4;
  desc.levels = 3;
  desc.sampling.filter = gpu::Filter::Nearest;
  gpu::Texture texture = gpu::createTexture(desc);
  Reader reader("textureLod(push.image, uv, 0)");
  uploadColor(texture, 1, kRedBytes, 2);
  gpu::setFirstLevel(texture, 2);
  CHECK_EQ(reader.read(texture), kRed);
  uploadColor(texture, 2, kGreenBytes, 1);
  gpu::setFirstLevel(texture, 1);
  for (int frame = 0; frame < 4; ++frame) { // each frame has its own table: all of them must know
    CHECK_EQ(reader.read(texture), kGreen);
    gpu::endFrame();
  }
  uploadColor(texture, 4, kBlueBytes, 0);
  gpu::setFirstLevel(texture, 0);
  for (int frame = 0; frame < 4; ++frame) {
    reader.draw(texture);
    gpu::endFrame();
  }
  CHECK_EQ(pixel(reader.picture, 1, 1), kBlue);
  gpu::destroy(texture);
}

GPU_TEST(numbers_are_used_again_once_the_gpu_is_done) {
  Reader reader("texture(push.image, uv)");
  gpu::Texture first = gpu::createTexture({});
  uploadColor(first, 1, kRedBytes);
  const uint32_t id = first.id;
  reader.draw(first);
  gpu::destroy(first); // still to be drawn with
  gpu::Texture second = gpu::createTexture({});
  uploadColor(second, 1, kGreenBytes);
  CHECK(second.id != id);
  CHECK_EQ(pixel(reader.picture, 1, 1), kRed);
  gpu::endFrame();
  gpu::Texture third = gpu::createTexture({});
  CHECK_EQ(third.id, id);
  uploadColor(third, 1, kBlueBytes);
  for (int frame = 0; frame < 3; ++frame) {
    CHECK_EQ(reader.read(third), kBlue);
    CHECK_EQ(reader.read(second), kGreen);
    gpu::endFrame();
  }
  gpu::destroy(second);
  gpu::destroy(third);
}

// The handle of a temporary would be of a texture that is gone
static_assert(std::is_convertible_v<const gpu::OwnedTexture &, gpu::Texture>);
static_assert(!std::is_convertible_v<gpu::OwnedTexture, gpu::Texture>);

GPU_TEST(owned_textures_go_with_their_owner) {
  const gpu::Texture made = target(2, 2);
  gpu::OwnedTexture owner = made;
  gpu::OwnedTexture other = std::move(owner);
  CHECK(!owner);
  CHECK(other.get() == made);
  gpu::Texture kept = other.release();
  CHECK(!other);
  uploadColor(kept, 2, kGreenBytes);
  CHECK_EQ(pixel(kept, 0, 0), kGreen); // still there
  other = kept;
  other = target(2, 2); // `kept` goes
  gpu::finish();
  gpu::endFrame();
  gpu::endFrame();
  gpu::endFrame();
  gpu::OwnedTexture again = target(2, 2);
  CHECK_EQ(again.get().id, made.id);
}

GPU_TEST(copies_between_levels_and_layers) {
  gpu::TextureDesc desc;
  desc.width = desc.height = 4;
  desc.levels = 3;
  desc.target = true;
  const gpu::OwnedTexture from = gpu::createTexture(desc);
  uploadColor(from, 4, kRedBytes, 0);
  uploadColor(from, 2, kGreenBytes, 1);
  uploadColor(from, 1, kBlueBytes, 2);
  desc.kind = gpu::TextureKind::Array;
  desc.levels = 1;
  desc.layers = 3;
  desc.width = desc.height = 3;
  const gpu::OwnedTexture to = gpu::createTexture(desc);
  for (int level = 0; level < 3; ++level)
    gpu::copy(from, to, gpu::Filter::Nearest, level, level);
  CHECK_EQ(pixel(to, 2, 2, 0, 0), kRed);
  CHECK_EQ(pixel(to, 2, 2, 0, 1), kGreen);
  CHECK_EQ(pixel(to, 0, 0, 0, 2), kBlue);
}

GPU_TEST(compressed_textures) {
  if (!gpu::limits().compressedTextures)
    return;
  gpu::TextureDesc desc;
  desc.format = gpu::Format::BC1;
  desc.width = desc.height = 6; // two blocks across, not whole
  gpu::Texture texture = gpu::createTexture(desc);
  CHECK_EQ(gpu::bytesOf(gpu::Format::BC1, 6, 6), size_t(32));
  const uint64_t block = 0x00000000F800F800ull; // both ends red
  const std::vector<uint64_t> blocks(4, block);
  gpu::upload(texture, blocks.data(), 32);
  Reader reader("texture(push.image, uv)");
  CHECK_EQ(reader.read(texture), kRed);
  gpu::destroy(texture);
}

GPU_TEST(what_the_gpu_cannot_have_is_none) {
  gpu::TextureDesc desc;
  desc.width = gpu::limits().maxTextureSize + 1;
  CHECK(!gpu::createTexture(desc));
  desc.width = 0;
  CHECK(!gpu::createTexture(desc));
  desc.width = desc.height = 4;
  desc.levels = 4; // 4, 2, 1 and then nothing
  CHECK(!gpu::createTexture(desc));
  desc.levels = 1;
  desc.samples = 3;
  CHECK(!gpu::createTexture(desc));
  desc.samples = 1;
  desc.kind = gpu::TextureKind::Volume;
  desc.target = true;
  CHECK(!gpu::createTexture(desc));
  const uint8_t few[3] = {};
  gpu::Texture texture = gpu::createTexture({});
  gpu::upload(texture, few, 3); // refused, with an error in the log
  CHECK(gpu::read(texture, 1).empty());
  CHECK(gpu::read(texture, 0, 1).empty());
  gpu::destroy(texture);
  gpu::destroy(texture); // nothing left to destroy
  CHECK_EQ(gpu::descOf(texture).width, 0);
}

GPU_TEST(buffers_are_updated_between_frames) {
  uint32_t values[4] = {1, 2, 3, 4};
  gpu::Buffer buffer = gpu::createBuffer(sizeof(values), values, "values");
  const uint32_t seven = 7, eight = 8;
  gpu::upload(buffer, &seven, 4, 4);
  gpu::upload(buffer, &eight, 4, 4); // the later one stays
  const std::vector<uint8_t> bytes = gpu::read(buffer, sizeof(values));
  if (bytes.size() == sizeof(values))
    std::memcpy(values, bytes.data(), sizeof(values));
  CHECK_EQ(values[0], 1u);
  CHECK_EQ(values[1], 8u);
  CHECK_EQ(values[3], 4u);
  gpu::upload(buffer, &seven, 4, 14); // past its end: refused
  CHECK(gpu::read(buffer, 32).empty());
  gpu::destroy(buffer);
}

GPU_TEST(frame_memory_outlives_a_finish) {
  const uint32_t number = 42;
  const gpu::Slice slice = gpu::allocate(&number, 1);
  gpu::finish();
  const gpu::Slice next = gpu::allocate(&number, 1);
  CHECK(next.address != slice.address);
  CHECK_EQ(*static_cast<const uint32_t *>(slice.data), 42u);
  const gpu::Slice aligned = gpu::allocate(1, 256);
  CHECK_EQ(aligned.address % 256, uint64_t(0));
  const gpu::Slice large = gpu::allocate(8u << 20);
  CHECK(large.data != nullptr);
}

GPU_TEST(reading_does_not_have_to_wait) {
  gpu::TextureDesc desc;
  desc.kind = gpu::TextureKind::Array;
  desc.layers = 2;
  desc.target = true;
  gpu::Texture texture = gpu::createTexture(desc), copied = gpu::createTexture(desc);
  gpu::Target target{texture};
  target.clear = {0.0f, 1.0f, 0.0f, 1.0f};
  gpu::beginPass({{target}, {}, "green"});
  gpu::endPass();
  gpu::copy(texture, copied, gpu::Filter::Nearest, 1);
  gpu::Reading first = gpu::startReading(copied, 0, 0), second = gpu::startReading(copied, 0, 1);
  CHECK(!gpu::isDone(second.work));
  for (int i = 0; i < 4; ++i)
    gpu::endFrame();
  CHECK(gpu::isDone(second.work));
  CHECK(gpu::finishReading(second) == (std::vector<uint8_t>{0, 255, 0, 255}));
  CHECK(!second);
  CHECK(gpu::finishReading(second).empty());
  CHECK(gpu::finishReading(first) == (std::vector<uint8_t>{0, 0, 0, 0}));
  gpu::destroy(texture);
  gpu::destroy(copied);
}

GPU_TEST(work_is_known_to_be_done) {
  const uint64_t work = gpu::recorded();
  CHECK(!gpu::isDone(work));
  gpu::finish();
  CHECK(gpu::isDone(work));
}

GPU_TEST(times_of_the_gpu) {
  gpu::Texture picture = target(2048, 2048);
  const uint32_t before = gpu::markTime();
  for (int i = 0; i < 20; ++i) {
    gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, glm::vec4(1)}}, {}, "clear"});
    gpu::endPass();
  }
  const uint32_t after = gpu::markTime();
  CHECK(before != 0 && after == before + 1);
  CHECK_EQ(gpu::markTime(), after);                     // nothing recorded since: the same moment
  CHECK(gpu::millisecondsBetween(before, after) < 0.0); // not yet
  gpu::finish();
  const double time = gpu::millisecondsBetween(before, after);
  CHECK(time > 0.0 && time < 1000.0);
  gpu::destroy(picture);
}

GPU_TEST(shader_errors_name_the_file_and_line) {
  const auto include = [](const std::string &name, std::string &text) {
    text = "float half_(float x) { return x * 0.5; }\nfloat broken() { return missing; }\n";
    return name == "part.glsl";
  };
  gpu::ShaderSource source{
      gpu::Stage::Fragment, "main.frag", "#version 460\n#include \"part.glsl\"\nvoid main() {}\n", {}};
  gpu::CompiledShader compiled = gpu::compileShader(source, include, false);
  CHECK(compiled.spirv.empty());
  CHECK_EQ(compiled.errors.substr(0, 12), std::string("part.glsl:2:"));
  source.text = "#version 460\nlayout(location = 0) out vec4 color;\nvoid main() { color = VALUE; }\n";
  source.defines = "#define VALUE vec4(1)\n";
  compiled = gpu::compileShader(source, include, false);
  CHECK(!compiled.spirv.empty());
  CHECK_EQ(compiled.errors, std::string());
  source.defines.clear();
  compiled = gpu::compileShader(source, include, false);
  CHECK_EQ(compiled.errors.substr(0, 12), std::string("main.frag:3:"));
  source.text = "#version 460\n#include \"nowhere.glsl\"\nvoid main() {}\n";
  CHECK(gpu::compileShader(source, include, false).spirv.empty());
}

GPU_TEST(a_file_goes_into_a_shader_once) {
  const auto include = [](const std::string &name, std::string &text) {
    text = name == "numbers.glsl" ? "const float half_ = 0.5;\n"
                                  : "#include \"numbers.glsl\"\nconst float whole = half_ * 2.0;\n";
    return true;
  };
  const gpu::ShaderSource source{gpu::Stage::Fragment,
                                 "main.frag",
                                 "#version 460\n#include \"numbers.glsl\"\n#include \"both.glsl\"\n"
                                 "layout(location = 0) out vec4 color;\nvoid main() { color = vec4(whole); }\n",
                                 {}};
  CHECK_EQ(gpu::compileShader(source, include, false).errors, std::string());
}
