// Passes, pipelines, draws and compute

#include "gpuTests.h"

using namespace gpuTests;

namespace {

const gpu::Texture kNone;
const Color kRed{255, 0, 0, 255}, kGreen{0, 255, 0, 255}, kBlue{0, 0, 255, 255}, kBlack{0, 0, 0, 255};

// A rectangle in clip space, counterclockwise, of one color, at a depth
struct Rectangle {
  glm::vec4 area{-1, -1, 1, 1}; // left, bottom, right, top
  glm::vec4 color{1};
  float depth = 0.5f;
};
const char *kRectangleVertex = R"(
layout(push_constant, scalar) uniform Push { vec4 area; vec4 color; float depth; } push;
void main() {
  const vec2 corners[6] = vec2[](vec2(0,0), vec2(1,0), vec2(1,1), vec2(0,0), vec2(1,1), vec2(0,1));
  gl_Position = vec4(mix(push.area.xy, push.area.zw, corners[gl_VertexIndex]), push.depth, 1);
})";
const char *kRectangleFragment = R"(
layout(push_constant, scalar) uniform Push { vec4 area; vec4 color; float depth; } push;
layout(location = 0) out vec4 color;
void main() { color = push.color; })";

struct Rectangles {
  gpu::Shader vertex = shader(gpu::Stage::Vertex, kRectangleVertex);
  gpu::Shader fragment = shader(gpu::Stage::Fragment, kRectangleFragment);
  gpu::PipelineDesc desc;
  Rectangles() {
    desc.vertex = vertex;
    desc.fragment = fragment;
    desc.colors = {gpu::Format::RGBA8};
  }
  ~Rectangles() {
    gpu::destroy(vertex);
    gpu::destroy(fragment);
  }
  void draw(const Rectangle &rectangle) {
    gpu::setPipeline(gpu::pipeline(desc));
    gpu::push(rectangle);
    gpu::draw(6);
  }
};

} // namespace

GPU_TEST(a_pass_draws_with_rows_going_up) {
  Rectangles rectangles;
  gpu::Texture picture = target(8, 8);
  gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {0, 0, 1, 1}}}, {}, "test"});
  rectangles.draw({{-1, -1, 0, 0}, {1, 0, 0, 1}}); // the bottom left quarter
  gpu::endPass();
  CHECK_EQ(pixel(picture, 0, 0), kRed);
  CHECK_EQ(pixel(picture, 3, 3), kRed);
  CHECK_EQ(pixel(picture, 4, 3), kBlue);
  CHECK_EQ(pixel(picture, 0, 7), kBlue);
  gpu::destroy(picture);
}

GPU_TEST(the_screen_has_its_top_row_first) {
  Rectangles rectangles;
  rectangles.desc.colors = {gpu::Format::Screen};
  CHECK_EQ(gpu::screenSize().x, 64);
  gpu::beginPass({{{gpu::screen(), 0, 0, gpu::Load::Clear, {0, 0, 1, 1}}}, {}, "test"});
  gpu::setScissor(0, 0, 64, 16); // the bottom half, as everywhere else
  rectangles.draw({{-1, -1, 1, 1}, {1, 0, 0, 1}});
  gpu::endPass();
  CHECK_EQ(pixel(gpu::screen(), 0, 0), kBlue);
  CHECK_EQ(pixel(gpu::screen(), 0, 31), kRed);
  // A copy of it is a picture like any other
  gpu::Texture picture = target(64, 32);
  gpu::copy(gpu::screen(), picture);
  CHECK_EQ(pixel(picture, 0, 0), kRed);
  CHECK_EQ(pixel(picture, 0, 31), kBlue);
  gpu::destroy(picture);
}

GPU_TEST(culling_keeps_counterclockwise_triangles) {
  Rectangles rectangles;
  for (const bool onScreen : {false, true}) {
    gpu::Texture picture = onScreen ? gpu::screen() : target(8, 8);
    rectangles.desc.colors = {onScreen ? gpu::Format::Screen : gpu::Format::RGBA8};
    gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {0, 0, 0, 1}}}, {}, "test"});
    rectangles.draw({{1, -1, -1, 1}, {1, 0, 0, 1}}); // mirrored: turns the other way
    gpu::endPass();
    CHECK_EQ(pixel(picture, 4, 4), kBlack);
    gpu::beginPass({{{picture, 0, 0, gpu::Load::Keep}}, {}, "test"});
    gpu::setCulling(false);
    rectangles.draw({{1, -1, -1, 1}, {1, 0, 0, 1}});
    gpu::setCulling(true);
    gpu::endPass();
    CHECK_EQ(pixel(picture, 4, 4), kRed);
    gpu::beginPass({{{picture, 0, 0, gpu::Load::Keep}}, {}, "test"});
    rectangles.draw({{-1, -1, 1, 1}, {0, 1, 0, 1}});
    gpu::endPass();
    CHECK_EQ(pixel(picture, 4, 4), kGreen);
    if (!onScreen)
      gpu::destroy(picture);
  }
}

GPU_TEST(depth_is_tested_written_and_read) {
  Rectangles rectangles;
  gpu::Texture picture = target(8, 8), depth = target(8, 8, gpu::Format::Depth);
  rectangles.desc.depth = gpu::Format::Depth;
  gpu::beginPass({{{picture}}, {depth, 0, 0, gpu::Load::Clear, glm::vec4(1)}, "test"});
  rectangles.draw({{-1, -1, 0, 1}, {1, 0, 0, 1}, 0.25f});
  rectangles.draw({{-1, -1, 1, 1}, {0, 1, 0, 1}, 0.5f}); // behind the first
  gpu::setDepth(gpu::Compare::Always, false);
  rectangles.draw({{-1, -1, 1, 0}, {0, 0, 1, 1}, 0.75f}); // over both, leaving the depth
  gpu::endPass();
  CHECK_EQ(pixel(picture, 0, 7), kRed);
  CHECK_EQ(pixel(picture, 7, 7), kGreen);
  CHECK_EQ(pixel(picture, 0, 0), kBlue);
  const std::vector<uint8_t> bytes = gpu::read(depth);
  float values[64] = {};
  CHECK_EQ(bytes.size(), sizeof(values));
  std::memcpy(values, bytes.data(), std::min(bytes.size(), sizeof(values)));
  CHECK_EQ(values[0], 0.25f);
  CHECK_EQ(values[7], 0.5f);
  gpu::destroy(picture);
  gpu::destroy(depth);
}

GPU_TEST(samples_are_a_count_the_gpu_has) {
  const int all = 1 | 2 | 4 | 8, noTwo = 1 | 4; // the second is what Mesa's software driver has
  CHECK_EQ(gpu::samplesFor(2, all), 2);
  CHECK_EQ(gpu::samplesFor(8, all), 8);
  CHECK_EQ(gpu::samplesFor(2, noTwo), 4);
  CHECK_EQ(gpu::samplesFor(8, noTwo), 4);
  CHECK_EQ(gpu::samplesFor(1, noTwo), 1);
  CHECK_EQ(gpu::samplesFor(4, 1), 1);
}

GPU_TEST(multisampled_targets_are_resolved) {
  Rectangles rectangles;
  const int samples = gpu::samplesFor(4);
  CHECK_EQ(samples, 4); // every GPU has it
  gpu::TextureDesc desc;
  desc.width = desc.height = 8;
  desc.samples = samples;
  desc.target = true;
  desc.name = "samples";
  gpu::Texture color = gpu::createTexture(desc);
  desc.format = gpu::Format::Depth;
  gpu::Texture depth = gpu::createTexture(desc);
  gpu::Texture picture = target(8, 8), resolvedDepth = target(8, 8, gpu::Format::Depth);
  rectangles.desc.samples = samples;
  rectangles.desc.depth = gpu::Format::Depth;
  gpu::beginPass({{{color, 0, 0, gpu::Load::Clear, {0, 0, 0, 1}, false, picture}},
                  {depth, 0, 0, gpu::Load::Clear, glm::vec4(1), false, resolvedDepth},
                  "test"});
  rectangles.draw({{-1, -1, 0.125f, 1}, {1, 0, 0, 1}, 0.25f}); // its edge halves a pixel
  gpu::endPass();
  CHECK_EQ(pixel(picture, 3, 0), kRed);
  CHECK_EQ(pixel(picture, 5, 0), kBlack);
  const Color edge = pixel(picture, 4, 0);
  CHECK(edge.r > 100 && edge.r < 155);
  float first = 0;
  const std::vector<uint8_t> bytes = gpu::read(resolvedDepth);
  if (bytes.size() >= sizeof(first))
    std::memcpy(&first, bytes.data(), sizeof(first));
  CHECK_EQ(first, 0.25f);
  for (gpu::Texture *texture : {&color, &depth, &picture, &resolvedDepth})
    gpu::destroy(*texture);
}

GPU_TEST(blending) {
  Rectangles rectangles;
  gpu::Texture picture = target(1, 1);
  const auto blended = [&](gpu::Blend blend, glm::vec4 color) {
    rectangles.desc.blends = {blend};
    gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {0, 0, 1, 1}}}, {}, "test"});
    rectangles.draw({{-1, -1, 1, 1}, color});
    gpu::endPass();
    return pixel(picture, 0, 0);
  };
  CHECK_EQ(blended(gpu::Blend::None, {1, 0, 0, 0.2f}), (Color{255, 0, 0, 51}));
  CHECK_EQ(blended(gpu::Blend::Alpha, {1, 0, 0, 0.2f}), (Color{51, 0, 204, 255}));
  CHECK_EQ(blended(gpu::Blend::Add, {1, 0, 0, 0.2f}), (Color{51, 0, 255, 255}));
  CHECK_EQ(blended(gpu::Blend::Premultiplied, {0.2f, 0, 0, 0.2f}), (Color{51, 0, 204, 255}));
  CHECK_EQ(blended(gpu::Blend::Multiply, {1, 1, 0.2f, 1}), (Color{0, 0, 51, 255}));
  CHECK_EQ(blended(gpu::Blend::Off, {1, 1, 1, 1}), kBlue);
  gpu::destroy(picture);
}

// What a real pass does: vertices, objects and draw commands read from memory, a texture chosen by each object
GPU_TEST(indirect_draws_read_everything_by_address) {
  gpu::Shader vertex = shader(gpu::Stage::Vertex, R"(
#include "textures.glsl"
struct Object { vec4 area; Texture image; };
layout(buffer_reference, scalar) readonly buffer Vertices { vec2 at[]; };
layout(buffer_reference, scalar) readonly buffer Objects { Object at[]; };
layout(push_constant, scalar) uniform Push { Vertices vertices; Objects objects; } push;
layout(location = 0) out vec2 uv;
layout(location = 1) flat out uint image;
void main() {
  Object object = push.objects.at[gl_InstanceIndex];
  uv = push.vertices.at[gl_VertexIndex];
  image = object.image.id;
  gl_Position = vec4(mix(object.area.xy, object.area.zw, uv), 0, 1);
})");
  gpu::Shader fragment = shader(gpu::Stage::Fragment, R"(
#include "textures.glsl"
layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint image;
layout(location = 0) out vec4 color;
void main() { color = texture(Texture(image), uv); })");
  const auto solid = [](uint32_t rgba) {
    gpu::Texture texture = gpu::createTexture({});
    gpu::upload(texture, &rgba, sizeof(rgba));
    return texture;
  };
  gpu::Texture red = solid(0xFF0000FFu), green = solid(0xFF00FF00u), picture = target(8, 8);
  const std::vector<glm::vec2> corners{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  const std::vector<uint16_t> indices{0, 1, 2, 0, 2, 3};
  gpu::Buffer vertices = gpu::createBuffer(corners.size() * sizeof(glm::vec2), corners.data(), "corners");
  gpu::Buffer indexBuffer = gpu::createBuffer(indices.size() * sizeof(uint16_t), indices.data(), "indices");
  struct Object {
    glm::vec4 area;
    gpu::Texture image;
  };
  const Object objects[] = {{{-1, -1, 0, 1}, red}, {{0, -1, 1, 0}, green}, {{0, 0, 1, 1}, kNone}};
  const gpu::DrawCommand commands[] = {{6, 2, 0, 0, 0}, {6, 1, 0, 0, 2}};
  struct {
    uint64_t vertices, objects;
  } push{gpu::address(vertices), gpu::allocate(objects, 3).address};
  gpu::PipelineDesc desc;
  desc.vertex = vertex;
  desc.fragment = fragment;
  desc.colors = {gpu::Format::RGBA8};
  const gpu::Slice commandMemory = gpu::allocate(commands, 2);
  gpu::beginPass({{{picture}}, {}, "test"});
  gpu::setPipeline(gpu::pipeline(desc));
  gpu::push(push);
  gpu::bindIndices(indexBuffer, false);
  gpu::drawIndexed(commandMemory, 2);
  gpu::endPass();
  CHECK_EQ(pixel(picture, 0, 0), kRed);
  CHECK_EQ(pixel(picture, 7, 0), kGreen);
  CHECK_EQ(pixel(picture, 7, 7), (Color{255, 255, 255, 255})); // no texture reads white
  for (gpu::Texture *texture : {&red, &green, &picture})
    gpu::destroy(*texture);
  gpu::destroy(vertices);
  gpu::destroy(indexBuffer);
  gpu::destroy(vertex);
  gpu::destroy(fragment);
}

GPU_TEST(compute_writes_buffers_and_textures) {
  gpu::Shader shaderHandle = shader(gpu::Stage::Compute, R"(
layout(local_size_x = 4, local_size_y = 4) in;
layout(set = 0, binding = 1) uniform writeonly image2D images[];
layout(buffer_reference, scalar) buffer Numbers { uint at[]; };
layout(push_constant, scalar) uniform Push { Numbers numbers; uint image; uint add; } push;
void main() {
  uint index = gl_GlobalInvocationID.y * 8 + gl_GlobalInvocationID.x;
  push.numbers.at[index] += index + push.add;
  imageStore(images[push.image], ivec2(gl_GlobalInvocationID.xy), vec4(0, 1, 0, 1));
})");
  gpu::TextureDesc desc;
  desc.width = desc.height = 8;
  desc.storage = true;
  desc.name = "written";
  gpu::Texture image = gpu::createTexture(desc);
  const std::vector<uint32_t> zeros(64, 0);
  gpu::Buffer numbers = gpu::createBuffer(64 * sizeof(uint32_t), zeros.data(), "numbers");
  struct {
    uint64_t numbers;
    uint32_t image, add;
  } push{gpu::address(numbers), image.id, 100};
  const gpu::Pipeline pipeline = gpu::computePipeline(shaderHandle);
  gpu::dispatch(pipeline, push, {2, 2, 1}, {image});
  gpu::dispatch(pipeline, push, {2, 2, 1}, {image}); // sees what the first has written
  const std::vector<uint8_t> bytes = gpu::read(numbers, 64 * sizeof(uint32_t));
  uint32_t last = 0;
  if (bytes.size() == 64 * sizeof(uint32_t))
    std::memcpy(&last, bytes.data() + 63 * sizeof(uint32_t), sizeof(last));
  CHECK_EQ(last, 2u * (63u + 100u));
  CHECK_EQ(pixel(image, 7, 7), kGreen);
  gpu::destroy(image);
  gpu::destroy(numbers);
  gpu::destroy(shaderHandle);
}

GPU_TEST(pipelines_are_made_ahead_and_shaders_replaced) {
  Rectangles rectangles;
  gpu::preparePipeline(rectangles.desc);
  gpu::preparePipeline(rectangles.desc); // once is enough
  CHECK(gpu::pipeline(rectangles.desc)); // whether a thread has it by now or not
  CHECK(gpu::isReady(rectangles.desc));
  CHECK_EQ(gpu::pipelinesWaiting(), size_t(0));
  const uint32_t before = gpu::pipeline(rectangles.desc).id;
  CHECK_EQ(gpu::pipeline(rectangles.desc).id, before);

  // Drawn with and destroyed in the same frame, as a shader edited while the game runs
  gpu::Texture picture = target(4, 4);
  gpu::beginPass({{{picture}}, {}, "test"});
  rectangles.draw({{-1, -1, 1, 1}, {1, 0, 0, 1}});
  gpu::endPass();
  gpu::destroy(rectangles.fragment);
  CHECK(!gpu::isReady(rectangles.desc));
  CHECK(!gpu::pipeline(rectangles.desc)); // its shader is gone
  CHECK_EQ(pixel(picture, 0, 0), kRed);
  gpu::PipelineDesc other = rectangles.desc;
  gpu::Shader replacement = shader(gpu::Stage::Fragment, kRectangleFragment);
  other.fragment = replacement;
  gpu::preparePipeline(other);
  gpu::destroy(replacement); // while a thread may be at it
  gpu::destroy(picture);
}

GPU_TEST(a_pipeline_with_a_broken_shader_draws_nothing) {
  Rectangles rectangles;
  gpu::Texture picture = target(4, 4);
  gpu::PipelineDesc broken = rectangles.desc;
  broken.fragment = gpu::createShader(gpu::Stage::Fragment, {}, "broken");
  gpu::draw(3); // outside a pass
  gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {0, 0, 1, 1}}}, {}, "test"});
  gpu::draw(3); // before any pipeline
  rectangles.draw({{-1, -1, 0, 1}, {1, 0, 0, 1}});
  gpu::setPipeline(gpu::pipeline(broken));
  gpu::push(Rectangle{{0, -1, 1, 1}, {0, 1, 0, 1}});
  gpu::draw(6); // not with the pipeline before it either
  gpu::endPass();
  CHECK_EQ(pixel(picture, 0, 0), kRed);
  CHECK_EQ(pixel(picture, 3, 0), kBlue);
  gpu::destroy(picture);
}

GPU_TEST(vertex_shaders_read_what_compute_wrote) {
  gpu::TextureDesc desc;
  desc.format = gpu::Format::RGBA8;
  desc.width = desc.height = 4;
  desc.storage = true;
  gpu::Texture written = gpu::createTexture(desc);
  gpu::Shader compute = shader(gpu::Stage::Compute, R"(
layout(local_size_x = 4, local_size_y = 4) in;
layout(set = 0, binding = 1) uniform image2D images[];
layout(push_constant, scalar) uniform Push { uint image; int again; } push;
void main() {
  const ivec2 at = ivec2(gl_GlobalInvocationID.xy);
  const vec4 before = push.again == 1 ? imageLoad(images[push.image], at) : vec4(0);
  imageStore(images[push.image], at, before + vec4(0, 0.5, 0, 1));
})");
  struct {
    uint32_t image;
    int again;
  } push{written.id, 0};
  const gpu::Pipeline pipeline = gpu::computePipeline(compute);
  gpu::dispatch(pipeline, &push, sizeof(push), {1, 1, 1}, {written});
  push.again = 1; // what it reads is what the first one wrote
  gpu::dispatch(pipeline, &push, sizeof(push), {1, 1, 1}, {written});

  gpu::PipelineDesc draws;
  draws.vertex = shader(gpu::Stage::Vertex, R"(
#include "textures.glsl"
layout(push_constant, scalar) uniform Push { Texture image; } push;
layout(location = 0) out vec4 color;
void main() {
  color = texelFetch(sampler2DOf(push.image), ivec2(0), 0);
  gl_Position = vec4(gl_VertexIndex == 1 ? 3 : -1, gl_VertexIndex == 2 ? 3 : -1, 0, 1);
})");
  draws.fragment = shader(gpu::Stage::Fragment, "layout(location = 0) in vec4 from;\n"
                                                "layout(location = 0) out vec4 color;\nvoid main() { color = from; }");
  draws.colors = {gpu::Format::RGBA8};
  gpu::Texture picture = target(4, 4);
  gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {}}}, {}, "test"});
  gpu::setPipeline(gpu::pipeline(draws));
  gpu::push(written);
  gpu::draw(3);
  gpu::endPass();
  CHECK_EQ(pixel(picture, 2, 2), kGreen);
  for (gpu::Shader *used : {&compute, &draws.vertex, &draws.fragment})
    gpu::destroy(*used);
  gpu::destroy(written);
  gpu::destroy(picture);
}

GPU_TEST(an_upload_replaces_what_compute_wrote) {
  gpu::Buffer counter = gpu::createBuffer(4, nullptr, "counter");
  gpu::Shader compute = shader(gpu::Stage::Compute, R"(
layout(buffer_reference, scalar) buffer Counter { uint value; };
layout(push_constant, scalar) uniform Push { Counter counter; } push;
void main() { push.counter.value = 5; })");
  const uint64_t address = gpu::address(counter);
  gpu::dispatch(gpu::computePipeline(compute), &address, sizeof(address), {1, 1, 1});
  gpu::endFrame();
  const uint32_t nine = 9;
  gpu::upload(counter, &nine, sizeof(nine));
  const std::vector<uint8_t> bytes = gpu::read(counter, 4);
  CHECK_EQ(bytes.empty() ? 0 : int(bytes[0]), 9);
  gpu::destroy(compute);
  gpu::destroy(counter);
}
