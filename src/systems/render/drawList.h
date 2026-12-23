#pragma once
// Parts of models to draw, gathered in any order: the alike ones go out together, as one draw of many instances.

#include "gpu/gpu.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

// A range of a mesh's indices with one material, and whose it is
struct DrawPart {
  bool cutOut = false;   // its material's alpha cuts holes in it; these come last
  uint32_t surface = 0;  // Material::getSurface
  uint32_t material = 0; // 0 too where a pass does not care which it is
  uint32_t mesh = 0;
  uint32_t firstIndex = 0, indexCount = 0;
  uint32_t instance = 0; // DrawList::addInstance's

  auto alike() const { return std::tie(cutOut, surface, material, mesh, firstIndex, indexCount); }
};

// Parts that are the same but for the instance
struct DrawRun {
  DrawPart part;
  uint32_t first = 0, count = 0; // of the instances placed
  uint64_t instances = 0;        // the address of the first
};

class DrawList {
public:
  void clear() {
    m_instances.clear();
    m_parts.clear();
    m_order.clear();
    m_sorted = true;
  }
  bool empty() const { return m_parts.empty(); }
  const std::vector<DrawPart> &parts() const { return m_parts; }
  const shaders::Instance &instance(uint32_t index) const { return m_instances[index]; }

  uint32_t addInstance(const shaders::Instance &instance) {
    m_instances.push_back(instance);
    return static_cast<uint32_t>(m_instances.size() - 1);
  }
  void addPart(const DrawPart &part) {
    const Key key{static_cast<uint64_t>(part.cutOut) << 63 | static_cast<uint64_t>(part.surface) << 32 | part.material,
                  static_cast<uint64_t>(part.mesh) << 32 | part.firstIndex, part.indexCount,
                  static_cast<uint32_t>(m_parts.size())};
    m_sorted = m_sorted && (m_order.empty() || m_order.back() < key);
    m_order.push_back(key);
    m_parts.push_back(part);
  }

  // Groups the parts whose instance passes `include`, and puts the instances into the frame's memory in that order.
  // `order`, when given, becomes which of them each is.
  template <typename Include>
  void place(std::vector<DrawRun> &runs, Include include, std::vector<uint32_t> *order = nullptr) {
    runs.clear();
    if (order)
      order->clear();
    if (m_parts.empty())
      return;
    if (!m_sorted) {
      std::sort(m_order.begin(), m_order.end());
      m_sorted = true;
    }
    const gpu::Slice slice = gpu::allocate(m_parts.size() * sizeof(shaders::Instance));
    auto *placed = static_cast<shaders::Instance *>(slice.data);
    if (!placed)
      return;
    uint32_t count = 0;
    for (const Key &key : m_order) {
      const DrawPart &part = m_parts[key.part];
      if (!include(part.instance))
        continue;
      if (runs.empty() || runs.back().part.alike() != part.alike())
        runs.push_back({part, count, 0, slice.address + count * sizeof(shaders::Instance)});
      placed[count++] = m_instances[part.instance];
      ++runs.back().count;
      if (order)
        order->push_back(part.instance);
    }
  }
  void place(std::vector<DrawRun> &runs, std::vector<uint32_t> *order = nullptr) {
    place(runs, [](uint32_t) { return true; }, order);
  }

private:
  // Where a part goes: alike ones together, in the order they came
  struct Key {
    uint64_t look, shape;
    uint32_t indexCount;
    uint32_t part; // in m_parts
    bool operator<(const Key &other) const {
      return look != other.look               ? look < other.look
             : shape != other.shape           ? shape < other.shape
             : indexCount != other.indexCount ? indexCount < other.indexCount
                                              : part < other.part;
    }
  };

  std::vector<shaders::Instance> m_instances;
  std::vector<DrawPart> m_parts;
  std::vector<Key> m_order;
  bool m_sorted = true;
};
