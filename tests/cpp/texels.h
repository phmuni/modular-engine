#pragma once
// What is in a texture, for the tests that look (gpu::read waits for the GPU)

#include "gpu/gpu.h"
#include <cstring>
#include <vector>

namespace testing {

// The texels of a level of one layer (a cube's face), as many T each as the texture's format has
template <typename T> std::vector<T> texelsOf(gpu::Texture texture, int level = 0, int layer = 0) {
  const std::vector<uint8_t> bytes = gpu::read(texture, level, layer);
  std::vector<T> texels(bytes.size() / sizeof(T));
  std::memcpy(texels.data(), bytes.data(), texels.size() * sizeof(T));
  return texels;
}

} // namespace testing
