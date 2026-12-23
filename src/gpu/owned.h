#pragma once
// A texture, buffer or shader that goes with whoever holds it

#include "gpu/gpu.h"
#include <utility>

namespace gpu {

template <typename Handle> class Owned {
public:
  Owned() = default;
  Owned(Handle handle) : m_handle(handle) {}
  Owned(Owned &&other) noexcept : m_handle(std::exchange(other.m_handle, {})) {}
  Owned &operator=(Owned &&other) noexcept {
    if (this != &other) {
      reset();
      m_handle = std::exchange(other.m_handle, {});
    }
    return *this;
  }
  ~Owned() { reset(); }

  void reset() {
    if (m_handle)
      destroy(m_handle);
  }
  // Gives it up: whoever takes the handle destroys it
  [[nodiscard]] Handle release() { return std::exchange(m_handle, {}); }

  // Not of a temporary, which destroys it before the handle is used
  Handle get() const & { return m_handle; }
  Handle get() const && = delete;
  operator Handle() const & { return m_handle; }
  operator Handle() const && = delete;
  explicit operator bool() const { return static_cast<bool>(m_handle); }

private:
  Handle m_handle;
};

using OwnedTexture = Owned<Texture>;
using OwnedBuffer = Owned<Buffer>;
using OwnedShader = Owned<Shader>;

} // namespace gpu
