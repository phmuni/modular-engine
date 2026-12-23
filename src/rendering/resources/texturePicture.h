#pragma once
// A texture's colors back on the CPU, whatever format the GPU keeps it in

#include "gpu/gpu.h"
#include <glm/glm.hpp>
#include <vector>

struct TexturePicture {
  int width = 0, height = 0;
  std::vector<glm::u8vec4> pixels; // as they are stored; the first row is v = 0
};

// From the largest of the texture's levels with no side over `maxSize`, or its last one (1: its average color). Waits
// for the GPU, and for what of the texture is still to be sent. Not inside a pass.
TexturePicture readPicture(gpu::Texture texture, int maxSize);
