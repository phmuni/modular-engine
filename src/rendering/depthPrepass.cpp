#include "rendering/depthPrepass.h"
#include "rendering/fullscreen.h"

void DepthPrepass::begin(glm::ivec2 size, bool withSurface) {
  size = glm::max(size, 1);
  if (!m_depth || sizeOf(m_depth) != size) {
    m_depth = makeTarget("prepass depth", gpu::Format::Depth, size);
    m_surface.reset();
  }
  if (!withSurface)
    m_surface.reset();
  else if (!m_surface)
    m_surface = makeTarget("prepass surface", gpu::Format::RGBA16F, size);

  gpu::PassDesc pass;
  pass.name = "depth prepass";
  pass.depth = {m_depth};
  pass.depth.clear = glm::vec4(1.0f);
  if (withSurface)
    pass.colors.push_back({m_surface});
  gpu::beginPass(pass);
}

void DepthPrepass::end() { gpu::endPass(); }
