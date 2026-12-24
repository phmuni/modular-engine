// The sizes the scene is drawn at, the shadow maps, counted drawing and the screen (see renderer.h).

#include "rendering/renderer.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
// Shaders ask how much of the depth around a place is at or past it, and the GPU filters the answers
gpu::OwnedTexture makeShadowMaps(const char *name, gpu::TextureKind kind, int size, int layers) {
  gpu::TextureDesc desc;
  desc.name = name;
  desc.kind = kind;
  desc.format = gpu::Format::Depth;
  desc.width = desc.height = size;
  desc.layers = layers;
  desc.target = true;
  desc.sampling.compare = true;
  desc.sampling.wrap = kind == gpu::TextureKind::Array ? gpu::Wrap::White : gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}

// 0, 2, 4 or 8: other numbers snap down (1 and below mean off)
int snapSamples(int samples) {
  if (samples >= 8)
    return 8;
  if (samples >= 4)
    return 4;
  return samples >= 2 ? 2 : 0;
}
} // namespace

void Renderer::init() {
  m_ready = true;
  m_screenSize = gpu::screenSize();
  m_postProcess.init();
  m_sunShadows = makeShadowMaps("sun shadows", gpu::TextureKind::Array, EngineConfig::SHADOW_CASCADE_SIZE,
                                EngineConfig::SHADOW_CASCADES);
  updateTargets();
}

void Renderer::shutdown() {
  m_ready = false;
  m_postProcess.shutdown();
  m_sunShadows.reset();
  m_pointShadows.reset();
}

void Renderer::beginFrame() {
  m_lastStats = std::exchange(m_stats, {});
  m_screenDrawn = false;
}

void Renderer::endScreenPass() {
  if (takeScreenPass())
    gpu::endPass();
}

void Renderer::endFrame() {
  endScreenPass();
  if (!m_screenDrawn) {
    gpu::beginPass({{screenTarget()}, {}, "nothing drawn"});
    gpu::endPass();
  }
  gpu::endFrame();
}

gpu::Target Renderer::screenTarget() {
  gpu::Target target{gpu::screen()};
  target.load = std::exchange(m_screenDrawn, true) ? gpu::Load::Keep : gpu::Load::Clear;
  target.clear = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
  return target;
}

void Renderer::countDraw(int meshes, int triangles) {
  m_stats.drawCalls += 1;
  m_stats.meshesDrawn += meshes;
  m_stats.triangles += triangles;
}

void Renderer::drawMesh(const Mesh &mesh, uint32_t firstIndex, uint32_t indexCount, shaders::Draw draw, int instances,
                        bool edges) {
  draw.vertices = mesh.vertexAddress();
  draw.skins = mesh.skinAddress();
  draw.lightmapUvs = mesh.lightmapUvAddress();
  gpu::push(draw);
  const uint32_t perIndex = edges ? 2 : 1; // a triangle's three sides have two ends each
  gpu::bindIndices(edges ? mesh.edgeBuffer() : mesh.indexBuffer());
  gpu::drawIndexed(indexCount * perIndex, static_cast<uint32_t>(instances), firstIndex * perIndex);
  countDraw(instances, static_cast<int>(indexCount / 3) * instances);
}

void Renderer::beginSunShadow(int cascade) {
  gpu::Target target{m_sunShadows, cascade};
  target.clear.x = 1.0f;
  gpu::beginPass({{}, target, "sun shadow"});
}

void Renderer::beginPointShadow(int slot, int face) {
  if (!m_pointShadows)
    m_pointShadows = makeShadowMaps("point shadows", gpu::TextureKind::CubeArray, EngineConfig::POINT_SHADOW_SIZE,
                                    EngineConfig::MAX_POINT_SHADOWS);
  gpu::Target target{m_pointShadows, slot * 6 + face};
  target.clear.x = 1.0f;
  gpu::beginPass({{}, target, "point shadow"});
}

void Renderer::setMsaa(int samples) {
  m_antialiasing.msaa = snapSamples(samples);
  updateTargets();
}

void Renderer::setFsrSharpness(float stops) {
  m_antialiasing.fsrSharpness = std::isfinite(stops) ? std::clamp(stops, kMinFsrSharpness, kMaxFsrSharpness)
                                                     : AntialiasingSettings().fsrSharpness;
}

void Renderer::applyAntialiasing(PostProcess::Settings &settings) const {
  settings.fxaa = m_antialiasing.fxaa;
  settings.fsr = m_antialiasing.fsr;
  settings.fsrSharpness = m_antialiasing.fsrSharpness;
}

std::vector<uint8_t> Renderer::readScreen(int &width, int &height) {
  const gpu::Texture screen = gpu::screen();
  endScreenPass();
  if (!m_screenDrawn) {
    gpu::beginPass({{screenTarget()}, {}, "nothing drawn"});
    gpu::endPass();
  }
  std::vector<uint8_t> pixels = gpu::read(screen);
  width = gpu::descOf(screen).width;
  height = gpu::descOf(screen).height;
  // Its alpha is not meaningful (blending writes into it); screenshots are opaque
  for (size_t i = 3; i < pixels.size(); i += 4)
    pixels[i] = 255;
  return pixels;
}

bool Renderer::saveScreenshot(const std::string &path) {
  int width = 0, height = 0;
  std::vector<uint8_t> pixels = readScreen(width, height);
  if (pixels.empty()) {
    LOG_E("[Renderer] No memory to read the screen back for %s", path.c_str());
    return false;
  }
  SDL_Surface *surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels.data(), width * 4);
  if (!surface) {
    LOG_E("[Renderer] Failed to create screenshot surface: %s", SDL_GetError());
    return false;
  }

  bool saved = SDL_SaveBMP(surface, path.c_str());
  SDL_DestroySurface(surface);
  if (!saved) {
    LOG_E("[Renderer] Failed to save screenshot to %s: %s", path.c_str(), SDL_GetError());
    return false;
  }

  LOG_I("[Renderer] Screenshot saved to %s", path.c_str());
  return true;
}

void Renderer::setScreenSize(glm::ivec2 size) {
  m_screenSize = glm::max(size, 1);
  if (m_view.active) { // the view stays inside the new size (the editor sets it again next frame)
    ViewRect keep = m_view;
    m_view = ViewRect();
    setViewRect(keep);
    return;
  }
  updateTargets();
}

void Renderer::setViewRect(const ViewRect &rect) {
  ViewRect wanted = rect;
  if (wanted.active) {
    // Inside the window, at least a pixel
    wanted.x = std::clamp(wanted.x, 0, m_screenSize.x - 1);
    wanted.y = std::clamp(wanted.y, 0, m_screenSize.y - 1);
    wanted.width = std::clamp(wanted.width, 1, m_screenSize.x - wanted.x);
    wanted.height = std::clamp(wanted.height, 1, m_screenSize.y - wanted.y);
  }
  if (wanted == m_view)
    return;
  m_view = wanted;
  updateTargets();
}

ViewRect Renderer::viewRect() const {
  return m_view.active ? m_view : ViewRect{0, 0, m_screenSize.x, m_screenSize.y, false};
}

void Renderer::setRenderScale(float scale) {
  // NaN would survive the clamp and size the targets with garbage
  m_renderScale = std::isnan(scale) ? 1.0f : std::clamp(scale, kMinRenderScale, kMaxRenderScale);
  m_drawScale = m_renderScale;
  updateTargets();
}

void Renderer::setDrawScale(float scale) {
  const float clamped = std::isnan(scale) ? m_renderScale : std::clamp(scale, kMinRenderScale, m_renderScale);
  if (clamped == m_drawScale)
    return;
  m_drawScale = clamped;
  updateTargets();
}

// The scene's targets follow the view's size times the draw scale; the screen is only drawn onto at the end
void Renderer::updateTargets() {
  if (!m_ready)
    return;
  // A target larger than the GPU allows would fail to be created: a 4K screen at 200 % is already 7680 pixels wide
  m_renderSize = glm::clamp(glm::ivec2(glm::round(glm::vec2(viewSize()) * m_drawScale)), 1,
                            std::max(gpu::limits().maxTextureSize, 1));
  m_postProcess.resize(m_renderSize, viewSize(), m_antialiasing.msaa);
  // The final pass fills the view, measured from the bottom
  m_postProcess.setOutputOrigin(m_view.active ? glm::ivec2(m_view.x, m_screenSize.y - m_view.y - m_view.height)
                                              : glm::ivec2(0));
  m_antialiasing.msaa = m_postProcess.samples(); // what the GPU gave
}
