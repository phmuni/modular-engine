// What the editor's and the launcher's windows are drawn with (editor/imguiRenderer.h), seen in the pixels of a target:
// where things go, what cuts them, their colors over what was there, and which way up a picture is.

#include "editor/imguiRenderer.h"
#include "engine/engine.h"
#include "imgui/imgui.h"
#include "testing.h"
#include "texels.h"
#include <array>
#include <vector>

TEST_CASE(imgui_renderer_places_cuts_and_pictures) {
  static constexpr int kSize = 64;
  using Pixel = std::array<uint8_t, 4>;
  steps.step(0, [] {
    ImGuiContext *before = ImGui::GetCurrentContext(), *own = ImGui::CreateContext();
    ImGui::SetCurrentContext(own);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(kSize / 2.0f, kSize / 2.0f); // on a display of two pixels a point
    io.DisplayFramebufferScale = ImVec2(2.0f, 2.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGuiRenderer renderer;
    renderer.makeFonts();

    gpu::TextureDesc desc;
    desc.width = desc.height = 2;
    desc.sampling.wrap = gpu::Wrap::Clamp;
    const gpu::OwnedTexture picture = gpu::createTexture(desc);
    const uint32_t texels[] = {0xFF0000FFu, 0xFF0000FFu, 0xFF00FF00u, 0xFF00FF00u}; // red below, green above
    gpu::upload(picture, texels, sizeof(texels));

    ImGui::NewFrame();
    ImDrawList *list = ImGui::GetBackgroundDrawList();
    list->AddRectFilled(ImVec2(2, 2), ImVec2(8, 8), IM_COL32(255, 0, 0, 255));
    list->AddRectFilled(ImVec2(20, 2), ImVec2(30, 8), IM_COL32(255, 255, 255, 128));
    list->PushClipRect(ImVec2(2, 14), ImVec2(6, 18));
    list->AddRectFilled(ImVec2(0, 10), ImVec2(12, 22), IM_COL32(0, 255, 0, 255));
    list->PopClipRect();
    list->AddImage(picture.get().id, ImVec2(20, 20), ImVec2(30, 30), ImVec2(0, 1), ImVec2(1, 0)); // its top on top
    ImGui::Render();

    desc.width = desc.height = kSize;
    desc.format = gpu::Format::Screen;
    desc.target = true;
    const gpu::OwnedTexture drawn = gpu::createTexture(desc);
    gpu::Target target{drawn};
    target.clear = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
    renderer.draw(target);
    const std::vector<Pixel> pixels = testing::texelsOf<Pixel>(drawn);
    ImGui::DestroyContext(own);
    ImGui::SetCurrentContext(before);

    CHECK_EQ(pixels.size(), size_t(kSize * kSize));
    if (pixels.size() != size_t(kSize * kSize))
      return;
    // In ImGui's points, from the top left. Red and blue may trade places (Format::Screen), so they are told apart by
    // the clear color, blue, at the corner.
    const auto at = [&pixels](float x, float y) {
      return pixels[size_t(kSize - 1 - int(y * 2)) * kSize + size_t(x * 2)];
    };
    const size_t blue = at(0, 0)[2] == 255 ? 2 : 0, red = 2 - blue;
    CHECK(at(0, 0)[blue] == 255 && at(0, 0)[red] == 0);
    CHECK(at(5, 5)[red] == 255 && at(5, 5)[blue] == 0);
    CHECK(at(9, 5)[blue] == 255 && at(5, 9)[blue] == 255);
    CHECK_NEAR(float(at(25, 5)[red]), 128.0f, 2.0f);
    CHECK_EQ(int(at(25, 5)[blue]), 255);
    CHECK_EQ(int(at(4, 16)[1]), 255);
    CHECK(at(4, 12)[1] == 0 && at(4, 20)[1] == 0 && at(9, 16)[1] == 0);
    CHECK(at(25, 21)[1] == 255 && at(25, 21)[red] == 0);
    CHECK(at(25, 29)[red] == 255 && at(25, 29)[1] == 0);
  });
}
