#pragma once
// For the passes over a whole picture: the textures they draw into, and drawing one

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include <algorithm>
#include <initializer_list>
#include <string_view>

// A texture to draw into and read, one level, clamped at its edges
inline gpu::OwnedTexture makeTarget(const char *name, gpu::Format format, glm::ivec2 size,
                                    gpu::Filter filter = gpu::Filter::Nearest, int samples = 1) {
  gpu::TextureDesc desc;
  desc.name = name;
  desc.format = format;
  desc.width = size.x;
  desc.height = size.y;
  desc.samples = samples;
  desc.target = true;
  desc.sampling.filter = filter;
  desc.sampling.wrap = gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}

inline glm::ivec2 sizeOf(gpu::Texture texture) {
  const gpu::TextureDesc &desc = gpu::descOf(texture);
  return {desc.width, desc.height};
}

// The shader of such passes, `fragment` over all of a picture. Its pipeline, for targets of these formats, is begun on
// another thread: ready, or nearly, when the pass is drawn.
inline Shader fullscreenShader(std::string_view fragment, std::initializer_list<gpu::Format> targets,
                               gpu::Blend blend = gpu::Blend::None) {
  Shader shader("fullscreen.vert", fragment);
  gpu::PipelineDesc desc;
  std::copy(targets.begin(), targets.end(), desc.colors.begin());
  desc.blends.fill(blend);
  shader.prepare(desc);
  return shader;
}

// Draws `shader`, made by fullscreenShader, over all of the open pass
template <typename Push>
void drawFullscreen(const Shader &shader, const Push &constants, gpu::Blend blend = gpu::Blend::None) {
  if (!shader.isValid())
    return;
  shader.use(blend);
  gpu::push(constants);
  gpu::draw(3);
}

// A pass that is only that, into `target`: over what it has with a blend, else in its place
template <typename Push>
void fullscreenPass(const char *name, gpu::Texture target, const Shader &shader, const Push &constants,
                    gpu::Blend blend = gpu::Blend::None) {
  gpu::Target into{target};
  into.load = blend == gpu::Blend::None ? gpu::Load::Discard : gpu::Load::Keep;
  gpu::beginPass({{into}, {}, name});
  drawFullscreen(shader, constants, blend);
  gpu::endPass();
}
