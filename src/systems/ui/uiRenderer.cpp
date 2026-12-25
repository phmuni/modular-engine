#include "systems/ui/uiRenderer.h"
#include "foundation/logger.h"
#include "rendering/fullscreen.h"
#include "rendering/renderer.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/DecorationTypes.h>
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stb_image/stb_image.h>

namespace {
// The indices, and the vertices right after them
struct Geometry {
  gpu::OwnedBuffer buffer;
  uint32_t indexCount = 0;
  uint64_t id = 0; // no other ever has it, not even one made where this was
};

struct Filter {
  enum class Kind { Opacity, Blur, Shadow, Colors, Mask };
  Kind kind = Kind::Opacity;
  float opacity = 1.0f;
  float sigma = 0.0f;
  glm::vec2 offset{0.0f};
  glm::vec4 color{0.0f};
  glm::mat4 colors{1.0f};
};

template <typename T> T *from(uintptr_t handle) { return reinterpret_cast<T *>(handle); }
template <typename T> uintptr_t handleOf(T value) { return reinterpret_cast<uintptr_t>(new T(std::move(value))); }

glm::vec2 toGlm(Rml::Vector2f value) { return {value.x, value.y}; }
glm::vec4 toGlm(Rml::ColourbPremultiplied color) {
  return glm::vec4(color.red, color.green, color.blue, color.alpha) / 255.0f;
}

// A matrix for colors whose alpha stays, from the rows of the red, the green and the blue
glm::mat4 colorRows(const glm::vec3 &red, const glm::vec3 &green, const glm::vec3 &blue, float added = 0.0f) {
  return glm::transpose(
      glm::mat4(glm::vec4(red, added), glm::vec4(green, added), glm::vec4(blue, added), glm::vec4(0, 0, 0, 1)));
}
glm::mat4 colorScale(float scale, float added = 0.0f) {
  return colorRows({scale, 0, 0}, {0, scale, 0}, {0, 0, scale}, added);
}
// From the colors as they are to all of the effect
glm::mat4 colorsToward(const glm::mat4 &effect, float amount) {
  return glm::mat4(1.0f) * (1.0f - amount) + effect * amount;
}

// The CSS filters that a matrix does (https://www.w3.org/TR/filter-effects-1)
std::optional<glm::mat4> colorsOf(const Rml::String &name, float value) {
  const glm::vec3 light(0.213f, 0.715f, 0.072f); // how bright each color looks
  if (name == "brightness")
    return colorScale(value);
  if (name == "contrast")
    return colorScale(value, 0.5f - 0.5f * value);
  if (name == "invert") {
    const float amount = std::clamp(value, 0.0f, 1.0f);
    return colorScale(1.0f - 2.0f * amount, amount);
  }
  if (name == "grayscale") {
    const glm::vec3 gray(0.2126f, 0.7152f, 0.0722f);
    return colorsToward(colorRows(gray, gray, gray), value);
  }
  if (name == "sepia")
    return colorsToward(colorRows({0.393f, 0.769f, 0.189f}, {0.349f, 0.686f, 0.168f}, {0.272f, 0.534f, 0.131f}), value);
  if (name == "saturate")
    return colorsToward(colorRows(light, light, light), 1.0f - value);
  if (name == "hue-rotate") {
    const glm::mat4 gray = colorRows(light, light, light);
    const glm::mat4 across =
        colorRows({-0.213f, -0.715f, 0.928f}, {0.143f, 0.140f, -0.283f}, {-0.787f, 0.715f, 0.072f});
    glm::mat4 turned = gray + (glm::mat4(1.0f) - gray) * std::cos(value) + across * std::sin(value);
    turned[3][3] = 1.0f;
    return turned;
  }
  return std::nullopt;
}
} // namespace

UiRenderer::UiRenderer()
    : m_plain("ui.vert", "ui.frag"), m_gradient("ui.vert", "ui.frag", "#define GRADIENT\n"),
      m_clipShape("ui.vert", "uiClip.frag"), m_copy("fullscreen.vert", "uiCopy.frag"),
      m_colors("fullscreen.vert", "uiColors.frag"), m_blur("fullscreen.vert", "uiBlur.frag"),
      m_shadow("fullscreen.vert", "uiShadow.frag") {
  // The two that most UIs start with
  gpu::PipelineDesc desc;
  desc.colors[0] = gpu::Format::Screen;
  desc.blends[0] = gpu::Blend::Premultiplied;
  m_plain.prepare(desc);
  m_gradient.prepare(desc);
}

bool UiRenderer::isValid() const {
  return m_plain.isValid() && m_gradient.isValid() && m_clipShape.isValid() && m_copy.isValid() && m_colors.isValid() &&
         m_blur.isValid() && m_shadow.isValid();
}

// --- The frame, and the passes into its layers ---

void UiRenderer::begin(Renderer &renderer) {
  m_renderer = &renderer;
  const ViewRect view = renderer.viewRect();
  m_corner = {view.x, renderer.screenSize().y - view.y - view.height};
  start({view.width, view.height});
  if (renderer.takeScreenPass()) {
    m_open = 0;
    startLayer(0);
  }
}

void UiRenderer::begin(gpu::Texture target, const glm::vec3 &background) {
  m_target = target;
  m_background = background;
  m_targetDrawn = false;
  m_corner = glm::ivec2(0);
  start(sizeOf(target));
  openLayer(0); // the color, also for a document that draws nothing
}

void UiRenderer::start(glm::ivec2 size) {
  if (size != m_size) {
    m_layers.clear();
    for (gpu::OwnedTexture *texture : {&m_filtered, &m_spare, &m_blurred, &m_mask, &m_frame})
      texture->reset();
    m_clips.clear();
  }
  m_size = size;
  m_layers.resize(std::max<size_t>(m_layers.size(), 1));
  m_layerCount = 1;
  m_clipped = false;
  m_clip = kNoClip;
  ++m_frameCount;
  m_scissor.reset();
  // RmlUi's elements may be turned out of the plane: nothing of them is cut away by how deep they are
  const glm::vec2 pixels(m_size);
  m_toClip = glm::ortho(0.0f, pixels.x, pixels.y, 0.0f, -10000.0f, 10000.0f);
  m_transform = m_toClip;
}

void UiRenderer::end() {
  closePass();
  m_renderer = nullptr;
  m_target = {};
}

void UiRenderer::closePass() {
  if (std::exchange(m_open, std::nullopt))
    gpu::endPass();
}

void UiRenderer::openLayer(size_t layer) {
  if (m_open == layer)
    return;
  closePass();
  Layer &into = m_layers[layer];
  if (layer == 0 && m_target) {
    gpu::Target target{m_target};
    target.load = std::exchange(m_targetDrawn, true) ? gpu::Load::Keep : gpu::Load::Clear;
    target.clear = glm::vec4(m_background, 1.0f);
    gpu::beginPass({{target}, {}, "ui preview"});
  } else if (layer == 0) {
    gpu::beginPass({{m_renderer->screenTarget()}, {}, "game ui"});
  } else {
    ensureTarget(into.texture, "ui layer");
    gpu::Target target{into.texture};
    target.load = std::exchange(into.drawn, true) ? gpu::Load::Keep : gpu::Load::Clear;
    gpu::beginPass({{target}, {}, "game ui layer"});
  }
  m_open = layer;
  startLayer(layer);
}

// What all that is drawn in a layer's pass, just opened, has in common
void UiRenderer::startLayer(size_t layer) const {
  if (layer == 0)
    gpu::setViewport(m_corner.x, m_corner.y, m_size.x, m_size.y);
  gpu::setCulling(false);
}

// As a texture to read. The frame itself is copied: what is behind an element is the game too
gpu::Texture UiRenderer::layerTexture(size_t layer) {
  if (layer > 0) {
    if (!m_layers[layer].drawn)
      openLayer(layer); // which empties it
    closePass();
    return m_layers[layer].texture;
  }
  closePass();
  if (m_target)
    return m_target;
  const glm::ivec2 screen = m_renderer->screenSize();
  if (!m_frame || sizeOf(m_frame) != screen)
    m_frame = makeTarget("ui backdrop", gpu::Format::RGBA8, screen, gpu::Filter::Linear);
  gpu::copy(gpu::screen(), m_frame);
  return m_frame;
}

void UiRenderer::ensureTarget(gpu::OwnedTexture &texture, const char *name, gpu::Format format) {
  if (!texture)
    texture = makeTarget(name, format, m_size, gpu::Filter::Linear);
}

// In the open pass
void UiRenderer::setScissor(const Region &region) const {
  const glm::ivec2 origin = m_open == 0u ? m_corner : glm::ivec2(0);
  const glm::ivec2 low = glm::clamp(region.low, glm::ivec2(0), m_size);
  const glm::ivec2 size = glm::max(glm::clamp(region.high, glm::ivec2(0), m_size) - low, 0);
  gpu::setScissor(origin.x + low.x, origin.y + low.y, size.x, size.y);
}

void UiRenderer::beginRegion(gpu::Texture target, const Region &region, bool keep) {
  closePass();
  gpu::Target into{target};
  into.load = keep ? gpu::Load::Keep : gpu::Load::Clear;
  gpu::beginPass({{into}, {}, "game ui effect"});
  setScissor(region);
}

// --- Geometry ---

Rml::CompiledGeometryHandle UiRenderer::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                        Rml::Span<const int> indices) {
  static_assert(sizeof(Rml::Vertex) == 20); // ui.glsl's UiVertex
  const size_t indexBytes = indices.size() * sizeof(int), vertexBytes = vertices.size() * sizeof(Rml::Vertex);
  if (indexBytes == 0 || vertexBytes == 0)
    return {};
  Geometry geometry;
  geometry.buffer = gpu::createBuffer(indexBytes + vertexBytes, nullptr, "ui geometry");
  if (!geometry.buffer)
    return {};
  gpu::upload(geometry.buffer, indices.data(), indexBytes);
  gpu::upload(geometry.buffer, vertices.data(), vertexBytes, indexBytes);
  geometry.indexCount = static_cast<uint32_t>(indices.size());
  geometry.id = ++m_geometryCount;
  return handleOf(std::move(geometry));
}

void UiRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) { delete from<Geometry>(geometry); }

void UiRenderer::draw(const Shader &shader, Rml::CompiledGeometryHandle handle, shaders::UiPush push,
                      Rml::Vector2f translation, gpu::Blend blend) {
  const Geometry &geometry = *from<Geometry>(handle);
  push.toClip = m_transform;
  push.vertices = gpu::address(geometry.buffer) + geometry.indexCount * sizeof(int);
  push.move = toGlm(translation);
  shader.use(blend);
  gpu::push(push);
  gpu::bindIndices(geometry.buffer);
  gpu::drawIndexed(geometry.indexCount);
}

void UiRenderer::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                                Rml::TextureHandle texture) {
  if (!drawing() || !geometry)
    return;
  openLayer(m_layerCount - 1);
  setScissor(region());
  shaders::UiPush push;
  push.picture.id = static_cast<uint32_t>(texture);
  push.clip = m_clipped ? clipTexture() : gpu::Texture();
  draw(m_plain, geometry, push, translation, gpu::Blend::Premultiplied);
}

void UiRenderer::SetTransform(const Rml::Matrix4f *transform) {
  m_transform = transform ? m_toClip * glm::make_mat4(transform->data()) : m_toClip;
}

// --- Clipping ---

void UiRenderer::EnableScissorRegion(bool enable) {
  if (!enable)
    m_scissor.reset(); // enabled, SetScissorRegion() follows
}

void UiRenderer::SetScissorRegion(Rml::Rectanglei region) {
  m_scissor = Region{{region.Left(), m_size.y - region.Bottom()}, {region.Right(), m_size.y - region.Top()}};
}

void UiRenderer::EnableClipMask(bool enable) { m_clipped = enable; }

void UiRenderer::RenderToClipMask(Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry,
                                  Rml::Vector2f translation) {
  if (!drawing() || !geometry)
    return;
  std::vector<ClipShape> shapes;
  if (operation == Rml::ClipMaskOperation::Intersect && m_clip != kNoClip)
    shapes = m_clips[m_clip].shapes;
  shapes.push_back({operation, from<Geometry>(geometry)->id, toGlm(translation), m_transform});
  const auto same = std::find_if(m_clips.begin(), m_clips.end(),
                                 [&](const Clip &clip) { return clip.texture && clip.shapes == shapes; });
  if (same != m_clips.end()) { // drawn before, in this frame or an earlier one
    same->lastUsed = m_frameCount;
    m_clip = static_cast<size_t>(same - m_clips.begin());
    return;
  }

  closePass();
  const gpu::Texture within = operation == Rml::ClipMaskOperation::Intersect ? clipTexture() : gpu::Texture();
  const size_t next = nextClip();
  Clip &clip = m_clips[next];
  ensureTarget(clip.texture, "ui clip", gpu::Format::R8);
  clip.shapes = std::move(shapes);
  clip.lastUsed = m_frameCount;
  ++m_clipsDrawn;
  const bool inverse = operation == Rml::ClipMaskOperation::SetInverse;
  gpu::Target target{clip.texture};
  target.clear = glm::vec4(inverse ? 1.0f : 0.0f);
  gpu::beginPass({{target}, {}, "game ui clip"});
  gpu::setCulling(false);
  shaders::UiPush push;
  push.inside = inverse ? 0.0f : 1.0f;
  push.clip = within;
  draw(m_clipShape, geometry, push, translation, gpu::Blend::None);
  gpu::endPass();
  m_clip = next;
}

gpu::Texture UiRenderer::clipTexture() const {
  return m_clip == kNoClip ? gpu::Texture() : m_clips[m_clip].texture.get();
}

// Where to draw a clip not kept: over one that neither this frame nor the last used, as one that moves leaves behind,
// else a new one, and with no room for more over the one unused for longest
size_t UiRenderer::nextClip() {
  size_t oldest = kNoClip;
  for (size_t i = 0; i < m_clips.size(); ++i)
    if (i != m_clip && (oldest == kNoClip || m_clips[i].lastUsed < m_clips[oldest].lastUsed))
      oldest = i;
  if (oldest != kNoClip && (m_clips[oldest].lastUsed + 1 < m_frameCount || m_clips.size() >= kMostClips))
    return oldest;
  m_clips.emplace_back();
  return m_clips.size() - 1;
}

// --- Textures ---

Rml::TextureHandle UiRenderer::LoadTexture(Rml::Vector2i &size, const Rml::String &source) {
  Rml::String file;
  if (!Rml::GetFileInterface()->LoadFile(source, file))
    return {};
  int channels = 0;
  stbi_set_flip_vertically_on_load_thread(0); // the texture loaders leave it on
  unsigned char *pixels = stbi_load_from_memory(reinterpret_cast<const unsigned char *>(file.data()),
                                                static_cast<int>(file.size()), &size.x, &size.y, &channels, 4);
  if (!pixels) {
    LOG_W("[GameUI] Could not read the image %s: %s", source.c_str(), stbi_failure_reason());
    return {};
  }
  const size_t bytes = static_cast<size_t>(size.x) * size.y * 4;
  for (size_t i = 0; i < bytes; i += 4)
    for (size_t channel = i; channel < i + 3; ++channel)
      pixels[channel] = static_cast<unsigned char>(pixels[channel] * pixels[i + 3] / 255);
  const Rml::TextureHandle texture = GenerateTexture({pixels, bytes}, size);
  stbi_image_free(pixels);
  return texture;
}

Rml::TextureHandle UiRenderer::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size) {
  gpu::TextureDesc desc;
  desc.name = "ui picture";
  desc.width = size.x;
  desc.height = size.y;
  const gpu::Texture texture = gpu::createTexture(desc);
  if (texture)
    gpu::upload(texture, source.data(), source.size());
  return texture.id;
}

void UiRenderer::ReleaseTexture(Rml::TextureHandle handle) {
  gpu::Texture texture{static_cast<uint32_t>(handle)};
  gpu::destroy(texture);
}

// --- Gradients ---

Rml::CompiledShaderHandle UiRenderer::CompileShader(const Rml::String &name, const Rml::Dictionary &parameters) {
  shaders::UiGradient gradient;
  if (name == "linear-gradient") {
    gradient.from = toGlm(Rml::Get(parameters, "p0", Rml::Vector2f(0.0f)));
    gradient.along = toGlm(Rml::Get(parameters, "p1", Rml::Vector2f(0.0f))) - gradient.from;
  } else if (name == "radial-gradient") {
    gradient.kind = 1;
    gradient.from = toGlm(Rml::Get(parameters, "center", Rml::Vector2f(0.0f)));
    gradient.along = 1.0f / toGlm(Rml::Get(parameters, "radius", Rml::Vector2f(1.0f)));
  } else if (name == "conic-gradient") {
    gradient.kind = 2;
    gradient.from = toGlm(Rml::Get(parameters, "center", Rml::Vector2f(0.0f)));
    const float angle = Rml::Get(parameters, "angle", 0.0f);
    gradient.along = {std::cos(angle), std::sin(angle)};
  } else {
    LOG_W("[GameUI] No decorator shader is called '%s'", name.c_str());
    return {};
  }
  gradient.repeats = Rml::Get(parameters, "repeating", false);
  const auto stops = parameters.find("color_stop_list");
  if (stops == parameters.end() || stops->second.GetType() != Rml::Variant::COLORSTOPLIST)
    return {};
  for (const Rml::ColorStop &stop : stops->second.GetReference<Rml::ColorStopList>()) {
    if (gradient.stops == shaders::kUiStops) {
      LOG_W("[GameUI] A gradient has more than %d colors: the others are left out", shaders::kUiStops);
      break;
    }
    gradient.positions[gradient.stops] = stop.position.number;
    gradient.colors[gradient.stops++] = toGlm(stop.color);
  }
  return handleOf(gradient);
}

void UiRenderer::ReleaseShader(Rml::CompiledShaderHandle shader) { delete from<shaders::UiGradient>(shader); }

void UiRenderer::RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry,
                              Rml::Vector2f translation, Rml::TextureHandle) {
  if (!drawing() || !shader || !geometry)
    return;
  openLayer(m_layerCount - 1);
  setScissor(region());
  shaders::UiPush push;
  push.gradient = gpu::allocateValue(*from<shaders::UiGradient>(shader));
  push.clip = m_clipped ? clipTexture() : gpu::Texture();
  draw(m_gradient, geometry, push, translation, gpu::Blend::Premultiplied);
}

// --- Layers ---

Rml::LayerHandle UiRenderer::PushLayer() {
  if (m_layerCount == m_layers.size())
    m_layers.emplace_back();
  m_layers[m_layerCount].drawn = false;
  return m_layerCount++;
}

void UiRenderer::PopLayer() {
  closePass(); // the next one pushed may be drawn into the same texture
  --m_layerCount;
}

void UiRenderer::readLayer(size_t layer) {
  const gpu::Texture source = layerTexture(layer);
  ensureTarget(m_filtered, "ui filtered");
  ensureTarget(m_spare, "ui filtered");
  shaders::UiCopyPush push;
  push.source = source;
  if (layer == 0 && m_renderer) { // the view's part of the window
    const glm::vec2 screen(m_renderer->screenSize());
    push.from = glm::vec2(m_corner) / screen;
    push.size = glm::vec2(m_size) / screen;
  }
  beginRegion(m_filtered, region());
  drawFullscreen(m_copy, push);
  gpu::endPass();
}

void UiRenderer::CompositeLayers(Rml::LayerHandle source, Rml::LayerHandle destination, Rml::BlendMode blend,
                                 Rml::Span<const Rml::CompiledFilterHandle> filters) {
  if (!drawing())
    return;
  readLayer(source);
  for (const Rml::CompiledFilterHandle filter : filters)
    if (filter)
      applyFilter(filter);

  openLayer(destination);
  setScissor(region());
  shaders::UiCopyPush push;
  push.source = m_filtered;
  push.clip = m_clipped ? clipTexture() : gpu::Texture();
  // The frame has the game in it: nothing of the UI's replaces that
  const bool replaces = blend == Rml::BlendMode::Replace && destination != 0;
  drawFullscreen(m_copy, push, replaces ? gpu::Blend::None : gpu::Blend::Premultiplied);
}

Rml::TextureHandle UiRenderer::SaveLayerAsTexture() {
  if (!drawing())
    return {};
  const gpu::Texture source = layerTexture(m_layerCount - 1);
  const Region part = region();
  const glm::ivec2 size = glm::max(part.high - part.low, 1);
  gpu::OwnedTexture saved = makeTarget("ui picture", gpu::Format::RGBA8, size, gpu::Filter::Linear);
  if (!saved)
    return {};
  // RmlUi's pictures have their first row at the top
  shaders::UiCopyPush push;
  push.source = source;
  push.from = glm::vec2(part.low.x, part.high.y) / glm::vec2(sizeOf(source));
  push.size = glm::vec2(size.x, -size.y) / glm::vec2(sizeOf(source));
  fullscreenPass("game ui effect", saved, m_copy, push);
  return saved.release().id; // RmlUi gives it back in ReleaseTexture()
}

// --- Filters ---

Rml::CompiledFilterHandle UiRenderer::SaveLayerAsMaskImage() {
  if (!drawing())
    return {};
  readLayer(m_layerCount - 1);
  std::swap(m_mask, m_filtered);
  Filter filter;
  filter.kind = Filter::Kind::Mask;
  return handleOf(filter);
}

Rml::CompiledFilterHandle UiRenderer::CompileFilter(const Rml::String &name, const Rml::Dictionary &parameters) {
  Filter filter;
  if (name == "opacity") {
    filter.opacity = Rml::Get(parameters, "value", 1.0f);
  } else if (name == "blur") {
    filter.kind = Filter::Kind::Blur;
    filter.sigma = Rml::Get(parameters, "sigma", 1.0f);
  } else if (name == "drop-shadow") {
    filter.kind = Filter::Kind::Shadow;
    filter.sigma = Rml::Get(parameters, "sigma", 0.0f);
    filter.color = toGlm(Rml::Get(parameters, "color", Rml::Colourb()).ToPremultiplied());
    filter.offset = toGlm(Rml::Get(parameters, "offset", Rml::Vector2f(0.0f)));
  } else if (const auto colors = colorsOf(name, Rml::Get(parameters, "value", 1.0f))) {
    filter.kind = Filter::Kind::Colors;
    filter.colors = *colors;
  } else {
    LOG_W("[GameUI] No filter is called '%s'", name.c_str());
    return {};
  }
  return handleOf(filter);
}

void UiRenderer::ReleaseFilter(Rml::CompiledFilterHandle filter) { delete from<Filter>(filter); }

// From m_filtered into m_spare, which then change places
void UiRenderer::applyFilter(Rml::CompiledFilterHandle handle) {
  const Filter &filter = *from<Filter>(handle);
  const Region part = region();
  shaders::UiCopyPush copy;
  copy.source = m_filtered;
  switch (filter.kind) {
  case Filter::Kind::Blur:
    blur(m_filtered, filter.sigma, part);
    return;
  case Filter::Kind::Opacity:
  case Filter::Kind::Mask:
    copy.opacity = filter.opacity;
    if (filter.kind == Filter::Kind::Mask)
      copy.mask = m_mask;
    beginRegion(m_spare, part);
    drawFullscreen(m_copy, copy);
    gpu::endPass();
    break;
  case Filter::Kind::Colors:
    beginRegion(m_spare, part);
    drawFullscreen(m_colors, shaders::UiColorsPush{filter.colors, m_filtered});
    gpu::endPass();
    break;
  case Filter::Kind::Shadow: {
    const glm::vec2 size(m_size);
    shaders::UiShadowPush shadow;
    shadow.source = m_filtered;
    shadow.move = glm::vec2(filter.offset.x, -filter.offset.y) / size;
    shadow.low = (glm::vec2(part.low) + 0.5f) / size;
    shadow.high = (glm::vec2(part.high) - 0.5f) / size;
    shadow.color = filter.color;
    beginRegion(m_spare, part);
    drawFullscreen(m_shadow, shadow);
    gpu::endPass();
    if (filter.sigma >= 0.5f)
      blur(m_spare, filter.sigma, part);
    beginRegion(m_spare, part, true);
    drawFullscreen(m_copy, copy, gpu::Blend::Premultiplied);
    gpu::endPass();
    break;
  }
  }
  std::swap(m_filtered, m_spare);
}

// A wide blur is a narrow one of a smaller picture: it is halved until the blur left is at most kWidest pixels
void UiRenderer::blur(gpu::Texture texture, float sigma, const Region &whole) {
  constexpr float kWidest = 3.0f;
  constexpr int kMostHalvings = 10;
  int halvings = 0;
  while (halvings < kMostHalvings && sigma / static_cast<float>(1 << halvings) >= kWidest)
    ++halvings;
  sigma = std::min(sigma / static_cast<float>(1 << halvings), kWidest);

  ensureTarget(m_blurred, "ui filtered");
  const glm::vec2 size(m_size);
  gpu::Texture now = texture, next = m_blurred;
  const auto pass = [&](const Region &part, const auto &draw) {
    beginRegion(next, part);
    draw();
    gpu::endPass();
    std::swap(now, next);
  };

  // Each pixel in the middle of four: an odd last row or column has no pair and is left out
  const glm::ivec2 half = glm::max(m_size / 2, 1);
  Region part = whole;
  for (int i = 0; i < halvings; ++i) {
    part.low = (part.low + 1) / 2;
    part.high = glm::max(part.high / 2, part.low);
    pass(part, [&] {
      gpu::setViewport(0, 0, half.x, half.y);
      shaders::UiCopyPush copy;
      copy.source = now;
      copy.size = glm::vec2(half * 2) / size;
      drawFullscreen(m_copy, copy);
    });
  }

  shaders::UiBlurPush push;
  push.low = (glm::vec2(part.low) + 0.5f) / size;
  push.high = (glm::vec2(part.high) - 0.5f) / size;
  float sum = 0.0f;
  for (int i = 0; i < 4; ++i) {
    push.weights[i] =
        sigma < 0.1f ? (i == 0 ? 1.0f : 0.0f) : std::exp(-static_cast<float>(i * i) / (2.0f * sigma * sigma));
    sum += push.weights[i] * (i == 0 ? 1.0f : 2.0f);
  }
  for (float &weight : push.weights)
    weight /= sum;
  for (const glm::vec2 direction : {glm::vec2(0.0f, 1.0f), glm::vec2(1.0f, 0.0f)})
    pass(part, [&] {
      push.source = now;
      push.texel = direction / size;
      drawFullscreen(m_blur, push);
    });

  // Back at its own size, into the texture it came in
  const auto enlarge = [&](const Region &onto) {
    const glm::ivec2 extent = onto.high - onto.low;
    if (extent.x <= 0 || extent.y <= 0)
      return;
    gpu::setViewport(onto.low.x, onto.low.y, extent.x, extent.y);
    shaders::UiCopyPush copy;
    copy.source = now;
    copy.from = glm::vec2(part.low) / size;
    copy.size = glm::vec2(part.high - part.low) / size;
    drawFullscreen(m_copy, copy);
  };
  if (now == texture) // one more, so that it is not read as it is written
    pass(part, [&] {
      shaders::UiCopyPush copy;
      copy.source = now;
      drawFullscreen(m_copy, copy);
    });
  pass(whole, [&] {
    enlarge(whole);
    // By a whole power of two, which does not tremble as the element moves; the edges it does not reach stay as above
    if (halvings > 0)
      enlarge({part.low * (1 << halvings), part.high * (1 << halvings)});
  });
}
