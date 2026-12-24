// HDR target (multisampled when MSAA is on), bloom mip chain, FXAA and FSR passes and the final composite pass.

#include "rendering/postProcess.h"

#include "foundation/profiler.h"
#include "rendering/fullscreen.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <utility>

namespace {
// Bloom levels from half size down. 5 spread a highlight widely; a 6th would be a few dozen texels across, and its
// blocky shape shows as a rectangle around bright objects.
constexpr int kBloomLevels = 5;
constexpr gpu::Format kSceneFormat = gpu::Format::RGBA16F;

// 0 (off) or a count the GPU has
int effectiveSamples(int requested) {
  const int samples = requested < 2 ? 1 : gpu::samplesFor(requested);
  return samples < 2 ? 0 : samples;
}

void ensureTarget(gpu::OwnedTexture &target, const char *name, gpu::Format format, glm::ivec2 size,
                  gpu::Filter filter = gpu::Filter::Linear) {
  if (!target || sizeOf(target) != size)
    target = makeTarget(name, format, size, filter);
}

gpu::OwnedTexture makeBloomLevel(glm::ivec2 size) {
  gpu::TextureDesc desc;
  desc.name = "bloom";
  // Half the memory of the other, which every GPU can write to
  desc.format = gpu::isWritable(gpu::Format::RG11B10F) ? gpu::Format::RG11B10F : gpu::Format::RGBA16F;
  desc.width = size.x;
  desc.height = size.y;
  desc.storage = true;
  desc.sampling.filter = gpu::Filter::Linear;
  desc.sampling.wrap = gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}
} // namespace

void PostProcess::init() {
  m_tonemap = fullscreenShader("tonemap.frag", {gpu::Format::Screen}); // straightToScreen
  gpu::PipelineDesc display;
  display.colors[0] = gpu::Format::RGBA8;
  m_tonemap.prepare(display);
  display.depth = gpu::Format::Depth; // with particles over it
  m_tonemap.prepare(display);
  m_composite = fullscreenShader("composite.frag", {gpu::Format::Screen});
  m_bloomDownsample = Shader("bloomDownsample.comp");
  m_bloomUpsample = Shader("bloomUpsample.comp");
  m_bloomDownsample.prepareCompute();
  m_bloomUpsample.prepareCompute();
}

void PostProcess::shutdown() { *this = PostProcess(); }

void PostProcess::resize(glm::ivec2 size, glm::ivec2 displaySize, int samples) {
  size = glm::max(size, 1);
  m_displaySize = glm::max(displaySize, 1);
  samples = effectiveSamples(samples);
  if (size == m_size && samples == m_samples && m_sceneColor)
    return;
  m_size = size;
  m_samples = samples;
  m_shown = {};
  m_use = {};
  m_previousDepth.reset();
  m_samplesColor.reset();
  m_samplesDepth.reset();
  m_sceneSoFar.reset();
  // 16-bit float color (alpha too, for blending) and depth. With MSAA these are what the samples resolve into.
  m_sceneColor = makeTarget("scene", kSceneFormat, size, gpu::Filter::Linear);
  m_sceneDepth = makeTarget("scene depth", gpu::Format::Depth, size);
  if (samples) {
    m_samplesColor = makeTarget("scene samples", kSceneFormat, size, gpu::Filter::Nearest, samples);
    m_samplesDepth = makeTarget("scene depth samples", gpu::Format::Depth, size, gpu::Filter::Nearest, samples);
  }
  ++m_sceneGeneration;
}

gpu::PipelineDesc PostProcess::sceneFormats() const {
  gpu::PipelineDesc desc;
  desc.colors[0] = kSceneFormat;
  desc.depth = gpu::Format::Depth;
  desc.samples = std::max(m_samples, 1);
  return desc;
}

void PostProcess::beginScenePass(gpu::Load load, const glm::vec3 &clearColor, bool last) {
  gpu::Target color, depth;
  color.load = depth.load = load;
  color.clear = glm::vec4(clearColor, 1.0f);
  depth.clear = glm::vec4(1.0f);
  if (m_samples) {
    color.texture = m_samplesColor;
    color.resolve = m_sceneColor;
    depth.texture = m_samplesDepth;
    color.store = depth.store = !last;
    if (last && m_use.readsDepth)
      depth.resolve = m_sceneDepth;
  } else {
    color.texture = m_sceneColor;
    depth.texture = m_sceneDepth;
    depth.store = !last || m_use.readsDepth;
  }
  gpu::beginPass({{color}, depth, "scene"});
}

void PostProcess::beginScene(const glm::vec3 &clearColor, const SceneUse &use) {
  m_shown = {};
  if (use.keepsPreviousDepth) {
    const bool known = m_use.readsDepth;
    std::swap(m_sceneDepth, m_previousDepth);
    if (!m_sceneDepth)
      m_sceneDepth = makeTarget("scene depth", gpu::Format::Depth, m_size);
    if (!known)
      m_previousDepth.reset();
  } else {
    m_previousDepth.reset();
  }
  m_use = use;
  if (!use.interrupted)
    m_sceneSoFar.reset();
  beginScenePass(gpu::Load::Clear, clearColor, !use.interrupted);
}

gpu::Texture PostProcess::interruptScene() {
  gpu::endPass();
  if (!m_sceneSoFar)
    m_sceneSoFar = makeTarget("scene so far", kSceneFormat, m_size, gpu::Filter::Linear);
  if (m_samples) { // the samples go on, and are resolved into the other of the two: nothing to copy
    std::swap(m_sceneColor, m_sceneSoFar);
  } else {
    PROFILE_GPU("opaque copy");
    gpu::copy(m_sceneColor, m_sceneSoFar);
  }
  return m_sceneSoFar;
}

void PostProcess::resumeScene() { beginScenePass(gpu::Load::Keep, {}, true); }

void PostProcess::endScene() { gpu::endPass(); }

glm::ivec2 PostProcess::shownSize() const { return m_shown ? sizeOf(m_shown) : m_size; }

glm::ivec2 PostProcess::displayTargetSize() const { return shownSize(); }

bool PostProcess::fsrUpscales(const Settings &settings) const {
  return settings.fsr && glm::any(glm::lessThan(shownSize(), m_displaySize));
}

// Whether the display target can be left out, the tone mapped scene going to the screen in the pass that adds the bloom
bool PostProcess::straightToScreen(const Settings &settings) const {
  return !settings.drawnOver && !settings.fxaa && shownSize() == m_displaySize;
}

void PostProcess::drawTonemap(const Settings &settings, gpu::Texture bloom) const {
  shaders::TonemapPush push;
  push.scene = sceneColor();
  push.bloom = bloom;
  push.bloomStrength = settings.bloomStrength;
  push.sharpening = fsrUpscales(settings) ? 0.0f : settings.sharpening;
  push.gammaCorrect = settings.gammaCorrect;
  drawFullscreen(m_tonemap, push);
}

bool PostProcess::beginDisplay(const Settings &settings) {
  if (straightToScreen(settings))
    return false;
  const glm::ivec2 size = shownSize();
  // Linear, since the final pass stretches it onto the screen when the render scale is not 1 (at 1 every sample lands
  // on a texel's center, so the image is untouched)
  ensureTarget(m_display, "display", gpu::Format::RGBA8, size);
  gpu::Target color{m_display}, depth;
  color.load = gpu::Load::Discard;
  if (settings.drawnOver) {
    if (size == m_size) {
      depth.texture = m_sceneDepth;
    } else {
      ensureTarget(m_displayDepth, "display depth", gpu::Format::Depth, size, gpu::Filter::Nearest);
      gpu::copy(m_sceneDepth, m_displayDepth);
      depth.texture = m_displayDepth;
    }
    depth.load = gpu::Load::Keep;
  }
  gpu::beginPass({{color}, depth, "display"});
  if (depth.texture)
    gpu::setDepth(gpu::Compare::Always, false);
  drawTonemap(settings, {});
  if (depth.texture)
    gpu::setDepth(gpu::Compare::LessEqual, false);
  return true;
}

void PostProcess::endDisplay() { gpu::endPass(); }

// The scene's highlights, spread: half its size. None when it is off or the scene is too small for any.
gpu::Texture PostProcess::drawBloom(const Settings &settings) {
  if (!settings.bloom)
    return {};
  glm::ivec2 size = shownSize();
  if (m_bloomDown.empty() || sizeOf(m_bloomDown[0]) != glm::max(size / 2, 1)) {
    m_bloomDown.clear();
    m_bloomUp.clear();
    for (int i = 0; i < kBloomLevels && size.x > 2 && size.y > 2; ++i) {
      size = glm::max(size / 2, 1);
      if (i > 0)
        m_bloomUp.push_back(makeBloomLevel(sizeOf(m_bloomDown.back())));
      m_bloomDown.push_back(makeBloomLevel(size));
    }
  }
  if (m_bloomDown.empty())
    return {};
  PROFILE_GPU("bloom");

  // One of `target` for each of its pixels, in groups of 8 by 8
  const auto step = [](const Shader &shader, auto push, gpu::Texture target) {
    push.target = target;
    push.texel = 1.0f / glm::vec2(sizeOf(push.source));
    push.pixel = 1.0f / glm::vec2(sizeOf(target));
    shader.dispatch(push, glm::uvec3((sizeOf(target) + 7) / 8, 1), {target});
  };
  // Down: scene -> half -> quarter..., the first step keeping only highlights
  shaders::BloomDownsamplePush down;
  down.threshold = settings.bloomThreshold;
  down.knee = settings.bloomThreshold * 0.25f;
  down.source = sceneColor();
  down.prefilter = 1;
  for (const gpu::OwnedTexture &level : m_bloomDown) {
    step(m_bloomDownsample, down, level);
    down.source = level;
    down.prefilter = 0;
  }
  // Up: each level added to the next larger one, ending in the half-size level
  gpu::Texture shown = m_bloomDown.back();
  for (size_t i = m_bloomUp.size(); i > 0; --i) {
    shaders::BloomUpsamplePush up;
    up.source = shown;
    up.larger = m_bloomDown[i - 1];
    shown = m_bloomUp[i - 1];
    step(m_bloomUpsample, up, shown);
  }
  return shown;
}

void PostProcess::finish(const Settings &settings, const gpu::Target &screen, bool staysOpen) {
  const gpu::Texture bloom = drawBloom(settings);
  const bool straight = straightToScreen(settings);

  // The display image through the filters. FXAA first, at the display target's size, so the upscale gets a clean image.
  gpu::Texture image = m_display;
  if (settings.fxaa) {
    PROFILE_GPU("fxaa");
    if (!m_fxaaShader.isValid())
      m_fxaaShader = fullscreenShader("fxaa.frag", {gpu::Format::RGBA8});
    ensureTarget(m_fxaa, "fxaa", gpu::Format::RGBA8, sizeOf(image));
    fullscreenPass("fxaa", m_fxaa, m_fxaaShader, shaders::FxaaPush{image, 1.0f / glm::vec2(sizeOf(image))});
    image = m_fxaa;
  }
  // FSR 1: EASU upscales render size -> screen size, RCAS sharpens. Only while the render size is below the screen's;
  // at 1 or above there is nothing to reconstruct, so the image goes straight on (above 1 it is a plain downsample).
  if (fsrUpscales(settings)) {
    PROFILE_GPU("fsr");
    if (!m_easu.isValid()) {
      m_easu = fullscreenShader("fsrEasu.frag", {gpu::Format::RGBA8});
      m_rcas = fullscreenShader("fsrRcas.frag", {gpu::Format::RGBA8});
    }
    ensureTarget(m_upscaled, "upscaled", gpu::Format::RGBA8, m_displaySize);
    ensureTarget(m_sharpened, "sharpened", gpu::Format::RGBA8, m_displaySize);
    fullscreenPass("fsr easu", m_upscaled, m_easu, shaders::FsrEasuPush{image, sizeOf(image), m_displaySize});
    fullscreenPass("fsr rcas", m_sharpened, m_rcas,
                   shaders::FsrRcasPush{m_upscaled, std::clamp(settings.fsrSharpness, 0.0f, 2.0f)});
    image = m_sharpened;
  }

  // Onto the screen, at its own size: this is where the render scale is undone (by the stretch, if FSR did not)
  PROFILE_GPU("composite");
  gpu::beginPass({{screen}, {}, "composite"});
  gpu::setViewport(m_outputOrigin.x, m_outputOrigin.y, m_displaySize.x, m_displaySize.y);
  gpu::setScissor(m_outputOrigin.x, m_outputOrigin.y, m_displaySize.x, m_displaySize.y);
  if (straight)
    drawTonemap(settings, bloom);
  else
    drawFullscreen(m_composite,
                   shaders::CompositePush{image, bloom, settings.bloomStrength, settings.gammaCorrect ? 1 : 0});
  if (!staysOpen)
    gpu::endPass();
}
