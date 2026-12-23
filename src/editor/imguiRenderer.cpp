#include "editor/imguiRenderer.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <cmath>
#include <imgui/imgui.h>

ImGuiRenderer::ImGuiRenderer() : m_shader("imgui.vert", "imgui.frag") {
  ImGuiIO &io = ImGui::GetIO();
  io.BackendRendererName = "Keep";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
}

void ImGuiRenderer::makeFonts() {
  unsigned char *pixels = nullptr;
  gpu::TextureDesc desc;
  desc.name = "editor fonts";
  desc.sampling.wrap = gpu::Wrap::Clamp;
  ImFontAtlas &fonts = *ImGui::GetIO().Fonts;
  fonts.GetTexDataAsRGBA32(&pixels, &desc.width, &desc.height);
  m_fonts = gpu::createTexture(desc);
  gpu::upload(m_fonts, pixels, gpu::bytesOf(desc.format, desc.width, desc.height));
  fonts.SetTexID(m_fonts.get().id);
}

void ImGuiRenderer::draw(const gpu::Target &screen) {
  const ImDrawData &data = *ImGui::GetDrawData();
  const glm::ivec2 size(std::lround(data.DisplaySize.x * data.FramebufferScale.x),
                        std::lround(data.DisplaySize.y * data.FramebufferScale.y));
  gpu::beginPass({{screen}, {}, "editor"});
  if (size.x > 0 && size.y > 0 && data.TotalIdxCount > 0 && m_shader.isValid()) {
    m_shader.use(gpu::Blend::Alpha);
    gpu::setCulling(false);
    shaders::WindowPush push;
    push.origin = {data.DisplayPos.x, data.DisplayPos.y};
    push.size = {data.DisplaySize.x, data.DisplaySize.y};
    for (const ImDrawList *list : data.CmdLists) {
      push.vertices = gpu::allocate(list->VtxBuffer.Data, static_cast<size_t>(list->VtxBuffer.Size)).address;
      const gpu::Slice indices = gpu::allocate(list->IdxBuffer.Data, static_cast<size_t>(list->IdxBuffer.Size));
      gpu::bindIndices(indices, sizeof(ImDrawIdx) == 4);
      for (const ImDrawCmd &command : list->CmdBuffer) {
        if (command.UserCallback) {
          if (command.UserCallback != ImDrawCallback_ResetRenderState) // nothing was changed that has to be reset
            command.UserCallback(list, &command);
          continue;
        }
        const glm::vec2 scale(data.FramebufferScale.x, data.FramebufferScale.y);
        const glm::ivec2 low =
            glm::max(glm::ivec2((glm::vec2(command.ClipRect.x, command.ClipRect.y) - push.origin) * scale), 0);
        const glm::ivec2 high =
            glm::min(glm::ivec2((glm::vec2(command.ClipRect.z, command.ClipRect.w) - push.origin) * scale), size);
        if (high.x <= low.x || high.y <= low.y)
          continue;
        gpu::setScissor(low.x, size.y - high.y, high.x - low.x, high.y - low.y); // rows go up
        push.picture.id = static_cast<uint32_t>(command.GetTexID());
        gpu::push(push);
        gpu::drawIndexed(command.ElemCount, 1, command.IdxOffset, static_cast<int32_t>(command.VtxOffset));
      }
    }
  }
  gpu::endPass();
}
