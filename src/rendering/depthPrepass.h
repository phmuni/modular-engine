#pragma once
// The depth of what the camera sees, drawn before the scene for what needs it then: ambient occlusion, screen-space
// reflections and refraction. Single-sampled, at the render size, or at the AO's (see ssao.h) when only that reads it.
// Reflections also need the surfaces: normals in view space (octahedral), roughness (above 1: unlit, no reflections).

#include "gpu/owned.h"
#include <glm/glm.hpp>

class DepthPrepass {
public:
  // Opens its pass, on targets of this size. Without `withSurface` only the depth is drawn, and nothing else exists.
  void begin(glm::ivec2 size, bool withSurface);
  void end();
  void shutdown() { *this = DepthPrepass(); }

  gpu::Texture depth() const { return m_depth; }
  gpu::Texture surface() const { return m_surface; }

private:
  gpu::OwnedTexture m_depth, m_surface;
};
