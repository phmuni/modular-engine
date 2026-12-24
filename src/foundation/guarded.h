#pragma once
// Reading an asset can fail in ways its reader does not foresee, running out of memory above all. Files are read on
// other threads, and an exception there comes out of the future on the main thread, frames later, where it would end
// the game: with this, what could not be read is only missing.

#include "foundation/logger.h"
#include <atomic>
#include <exception>
#include <new>
#include <string>

namespace Guarded {
// For the tests: every read runs out of memory
inline std::atomic<bool> s_outOfMemory{false};

// What `read` gives, or `failed` with the reason in the log when it throws. `what` names it there ("the model x.glb").
template <typename Read, typename Result> Result read(const std::string &what, Read &&read, Result failed) {
  try {
    if (s_outOfMemory)
      throw std::bad_alloc();
    return read();
  } catch (const std::bad_alloc &) {
    LOG_E("[Resources] There is not enough memory to read %s", what.c_str());
  } catch (const std::exception &error) {
    LOG_E("[Resources] Could not read %s: %s", what.c_str(), error.what());
  }
  return failed;
}
} // namespace Guarded
