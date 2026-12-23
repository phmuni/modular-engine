#pragma once
// Draws Dear ImGui's windows, the editor's and the launcher's, with the GPU layer. A picture's ImTextureID is its
// gpu::Texture's number: ImGui::Image(texture.id, size).

#include "gpu/owned.h"
#include "rendering/resources/shader.h"

class ImGuiRenderer {
public:
  // Of the current context
  ImGuiRenderer();
  // The font atlas as it is now; again after its fonts change
  void makeFonts();
  // ImGui::GetDrawData() in a pass of its own, over what `screen` has (Target::load)
  void draw(const gpu::Target &screen);

private:
  Shader m_shader;
  gpu::OwnedTexture m_fonts;
};
