#include "systems/editor/keepStyle.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <glad/glad.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <stb_image/stb_image.h>

namespace {
constexpr float kLogoFoot = 0.721f; // where the tower stands in brand/logo.png, from its top: the p goes below

ImVec4 rgb(unsigned hex, float alpha = 1.0f) {
  return ImVec4(static_cast<float>(hex >> 16 & 0xFF) / 255.0f, static_cast<float>(hex >> 8 & 0xFF) / 255.0f,
                static_cast<float>(hex & 0xFF) / 255.0f, alpha);
}

struct Picture {
  unsigned texture = 0;
  int width = 0, height = 0;
};

Picture loadPicture(const char *file) {
  Picture made;
  int channels = 0;
  stbi_set_flip_vertically_on_load_thread(0); // the texture loaders leave it on
  unsigned char *pixels = stbi_load(EngineConfig::resolveAsset(file).c_str(), &made.width, &made.height, &channels, 4);
  if (!pixels)
    return Picture{};
  GLint bound = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
  glGenTextures(1, &made.texture);
  glBindTexture(GL_TEXTURE_2D, made.texture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, made.width, made.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  glGenerateMipmap(GL_TEXTURE_2D);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(bound));
  stbi_image_free(pixels);
  return made;
}

// An item of the current window, `height` high; nothing without the picture
void drawPicture(const Picture &picture, float height, float top, ImU32 tint) {
  if (!picture.texture)
    return;
  const ImVec2 size(height * static_cast<float>(picture.width) / static_cast<float>(picture.height), height);
  ImVec2 at = ImGui::GetCursorScreenPos();
  at.y += top;
  ImGui::Dummy(size);
  ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(picture.texture), at,
                                       ImVec2(at.x + size.x, at.y + size.y), ImVec2(0, 0), ImVec2(1, 1), tint);
}
} // namespace

void KeepStyle::apply() {
  ImGui::StyleColorsDark();
  ImGuiStyle &style = ImGui::GetStyle();
  style.WindowRounding = 6.0f;
  style.ChildRounding = 4.0f;
  style.PopupRounding = 6.0f;
  style.FrameRounding = 4.0f;
  style.GrabRounding = 4.0f;
  style.TabRounding = 4.0f;
  style.ScrollbarRounding = 6.0f;

  // The dark theme of the brand: its background, its letters, its secondary text and the stone of the tower, with
  // greys between them for what is raised, pointed at or pressed
  const unsigned background = 0x232427, sunk = 0x1B1C1F, raised = 0x303236, control = 0x3A3C41, over = 0x4A4D53,
                 pressed = 0x5A5E65, stone = 0x9A9DA3, letters = 0xF2F2F4, secondary = 0xA7AAB0, blueStone = 0x7F8894;
  ImVec4 *c = style.Colors;
  c[ImGuiCol_Text] = c[ImGuiCol_CheckMark] = c[ImGuiCol_InputTextCursor] = c[ImGuiCol_SliderGrabActive] = rgb(letters);
  c[ImGuiCol_TextDisabled] = rgb(secondary);
  c[ImGuiCol_WindowBg] = rgb(background);
  c[ImGuiCol_PopupBg] = rgb(0x2A2B2F, 0.98f);
  c[ImGuiCol_Border] = c[ImGuiCol_Separator] = c[ImGuiCol_TableBorderStrong] = rgb(control);
  c[ImGuiCol_TableBorderLight] = rgb(raised);
  c[ImGuiCol_FrameBg] = rgb(raised);
  c[ImGuiCol_FrameBgHovered] = rgb(control);
  c[ImGuiCol_FrameBgActive] = rgb(over);
  c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = rgb(sunk);
  c[ImGuiCol_DockingEmptyBg] = rgb(sunk);
  c[ImGuiCol_ScrollbarBg] = rgb(sunk, 0.5f);
  c[ImGuiCol_ScrollbarGrab] = rgb(control);
  c[ImGuiCol_ScrollbarGrabHovered] = rgb(over);
  c[ImGuiCol_ScrollbarGrabActive] = rgb(pressed);
  c[ImGuiCol_SliderGrab] = rgb(stone);
  c[ImGuiCol_Button] = c[ImGuiCol_Header] = rgb(control);
  c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = rgb(over);
  c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = rgb(pressed);
  c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_ResizeGripHovered] = rgb(blueStone);
  c[ImGuiCol_SeparatorActive] = c[ImGuiCol_ResizeGripActive] = rgb(stone);
  c[ImGuiCol_ResizeGrip] = rgb(control);
  c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = rgb(sunk);
  c[ImGuiCol_TabHovered] = rgb(over);
  c[ImGuiCol_TabSelected] = rgb(control);
  c[ImGuiCol_TabDimmedSelected] = rgb(raised);
  c[ImGuiCol_TabSelectedOverline] = rgb(stone);
  c[ImGuiCol_TabDimmedSelectedOverline] = rgb(control);
  c[ImGuiCol_DockingPreview] = rgb(stone, 0.5f);
  c[ImGuiCol_PlotLines] = c[ImGuiCol_PlotHistogram] = rgb(stone);
  c[ImGuiCol_PlotLinesHovered] = c[ImGuiCol_PlotHistogramHovered] = rgb(letters);
  c[ImGuiCol_TableHeaderBg] = rgb(raised);
  c[ImGuiCol_TextLink] = c[ImGuiCol_NavCursor] = c[ImGuiCol_DragDropTarget] = rgb(0xB8BBC0);
  c[ImGuiCol_TextSelectedBg] = rgb(blueStone, 0.5f);
}

void KeepStyle::addFonts(float size) {
  ImFontAtlas &atlas = *ImGui::GetIO().Fonts;
  const std::string path = EngineConfig::resolveAsset("ui/fonts/Inter-Regular.ttf");
  std::error_code error;
  // ImGui stops the program at a file that is not there
  if (std::filesystem::exists(path, error) && atlas.AddFontFromFileTTF(path.c_str(), size))
    return;
  LOG_W("[Editor] no font %s", path.c_str());
  ImFontConfig own;
  own.SizePixels = size;
  atlas.AddFontDefault(&own);
}

// The pictures are kept for the program's life: there is one window, and its context takes the textures with it
void KeepStyle::mark(float height) {
  static const Picture picture = loadPicture("brand/mark.png");
  // Where the line's text starts, as in a menu bar
  drawPicture(picture, height, ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset, ImGui::GetColorU32(rgb(0x9A9DA3)));
}

float KeepStyle::logo(float height) {
  static const Picture picture = loadPicture("brand/logo.png");
  drawPicture(picture, height, 0.0f, IM_COL32_WHITE);
  return height * kLogoFoot;
}

void KeepStyle::setWindowIcon(SDL_Window *window) {
  int width = 0, height = 0, channels = 0;
  stbi_set_flip_vertically_on_load_thread(0);
  unsigned char *pixels =
      stbi_load(EngineConfig::resolveAsset("brand/icon.png").c_str(), &width, &height, &channels, 4);
  if (!pixels)
    return; // a game may leave it out: the window has the system's icon
  if (SDL_Surface *icon = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4)) {
    SDL_SetWindowIcon(window, icon); // copied
    SDL_DestroySurface(icon);
  }
  stbi_image_free(pixels);
}
