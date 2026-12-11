#pragma once
// A screenshot (Engine::captureScreenshot), read back as its pixels.

#include "testing.h"
#include <SDL3/SDL.h>
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

struct Picture {
  int width = 0, height = 0;
  std::vector<glm::vec3> pixels; // 0 to 255, the top row first

  // x and y from 0 to 1, from the top left corner
  glm::vec3 at(float x, float y) const {
    if (pixels.empty())
      return glm::vec3(-1.0f);
    const int px = glm::clamp(static_cast<int>(x * static_cast<float>(width)), 0, width - 1);
    const int py = glm::clamp(static_cast<int>(y * static_cast<float>(height)), 0, height - 1);
    return pixels[static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)];
  }
  // How bright it is around there, on average
  float brightness(float x, float y, float reach = 0.01f) const {
    float sum = 0.0f;
    for (int j = -3; j <= 3; ++j)
      for (int i = -3; i <= 3; ++i) {
        const glm::vec3 color = at(x + reach * static_cast<float>(i) / 3.0f, y + reach * static_cast<float>(j) / 3.0f);
        sum += (color.x + color.y + color.z) / 3.0f;
      }
    return sum / 49.0f;
  }
};

inline Picture readPicture(const std::string &path) {
  Picture picture;
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + path);
    return picture;
  }
  picture.width = rgba->w;
  picture.height = rgba->h;
  for (int y = 0; y < rgba->h; ++y)
    for (int x = 0; x < rgba->w; ++x) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch + x * 4;
      picture.pixels.emplace_back(p[0], p[1], p[2]);
    }
  SDL_DestroySurface(rgba);
  return picture;
}
