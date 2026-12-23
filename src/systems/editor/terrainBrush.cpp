#include "systems/editor/terrainBrush.h"
#include <algorithm>
#include <cmath>

namespace terrainBrush {

float falloff(float distance, float radius) {
  if (!(radius > 0.0f) || distance >= radius)
    return 0.0f;
  const float t = 1.0f - (distance / radius) * (distance / radius);
  return t * t;
}

namespace {
uint16_t toHeight(float value) { return static_cast<uint16_t>(std::lround(glm::clamp(value, 0.0f, 65535.0f))); }

// More of one layer, and less of the others in the proportion they have; 255 together
glm::u8vec4 painted(const glm::u8vec4 &from, int layer, float amount) {
  const int had = from[layer];
  // At least one, so a light touch gets there
  const int has = std::clamp(had + std::max(static_cast<int>(std::lround((255 - had) * amount)), 1), 0, 255);
  glm::u8vec4 result(0);
  result[layer] = static_cast<uint8_t>(has);
  int rest = 255 - has, others = 255 - had;
  for (int i = 0; i < 4; ++i) {
    if (i == layer || others <= 0)
      continue;
    // Of what is left, this one's share; the last one takes all of it
    const int share = std::min(rest, (rest * from[i] + others / 2) / others);
    result[i] = static_cast<uint8_t>(share);
    rest -= share;
    others -= from[i];
  }
  result[layer] = static_cast<uint8_t>(result[layer] + rest);
  return result;
}
} // namespace

bool apply(TerrainData &data, const Dab &dab) {
  if (dab.tool == Tool::None || !(dab.radius > 0.0f) || !(dab.amount > 0.0f) || dab.layer < 0 || dab.layer > 3 ||
      !std::isfinite(dab.center.x) || !std::isfinite(dab.center.y) || !std::isfinite(dab.target))
    return false;
  const float last = static_cast<float>(data.samples - 1);
  const glm::vec2 low = glm::ceil(dab.center - dab.radius), high = glm::floor(dab.center + dab.radius);
  if (low.x > last || low.y > last || high.x < 0.0f || high.y < 0.0f)
    return false;
  const glm::ivec4 area(glm::ivec2(glm::max(low, 0.0f)), glm::ivec2(glm::min(high, last)));
  const bool part = dab.tool == Tool::Smooth || dab.tool == Tool::Flatten || dab.tool == Tool::Paint;
  const float amount = part ? std::min(dab.amount, 1.0f) : dab.amount;

  std::vector<float> smooth;
  const int width = area.z - area.x + 1;
  if (dab.tool == Tool::Smooth)
    for (int z = area.y; z <= area.w; ++z)
      for (int x = area.x; x <= area.z; ++x) {
        float sum = 0.0f;
        for (int dz = -2; dz <= 2; ++dz)
          for (int dx = -2; dx <= 2; ++dx)
            sum +=
                data.heights[data.at(std::clamp(x + dx, 0, data.samples - 1), std::clamp(z + dz, 0, data.samples - 1))];
        smooth.push_back(sum / 25.0f);
      }

  bool changed = false;
  for (int z = area.y; z <= area.w; ++z)
    for (int x = area.x; x <= area.z; ++x) {
      const float felt = falloff(glm::distance(glm::vec2(x, z), dab.center), dab.radius) * amount;
      if (felt <= 0.0f)
        continue;
      const size_t at = data.at(x, z);
      if (dab.tool == Tool::Paint) {
        // Too little to see, which the rounding in painted() would make something of
        if (felt < 0.004f)
          continue;
        const glm::u8vec4 now = painted(data.weights[at], dab.layer, felt);
        changed = changed || now != data.weights[at];
        data.weights[at] = now;
        continue;
      }
      const float was = data.heights[at];
      float wanted = was;
      switch (dab.tool) {
      case Tool::Raise:
        wanted = was + felt;
        break;
      case Tool::Lower:
        wanted = was - felt;
        break;
      case Tool::Smooth:
        wanted = glm::mix(was, smooth[static_cast<size_t>(z - area.y) * width + x - area.x], felt);
        break;
      case Tool::Flatten:
        wanted = glm::mix(was, dab.target, felt);
        break;
      default:
        break;
      }
      const uint16_t now = toHeight(wanted);
      changed = changed || now != data.heights[at];
      data.heights[at] = now;
    }
  if (changed)
    data.touch(area);
  return changed;
}

} // namespace terrainBrush
