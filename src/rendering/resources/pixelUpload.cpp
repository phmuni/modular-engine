#include "rendering/resources/pixelUpload.h"

namespace PixelUpload {

namespace {
GLuint g_buffer = 0; // the one staged and not done yet
} // namespace

const void *stage(const void *data, size_t bytes) {
  // A buffer of its own each time, deleted once the copy is queued (GL keeps it until the GPU is done with it).
  // Refilling one buffer, even orphaned first, let Apple's driver overwrite bytes a queued copy had still to read.
  glGenBuffers(1, &g_buffer);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, g_buffer);
  glBufferData(GL_PIXEL_UNPACK_BUFFER, static_cast<GLsizeiptr>(bytes), data, GL_STREAM_DRAW);
  return nullptr;
}

void done() {
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  if (g_buffer != 0) {
    glDeleteBuffers(1, &g_buffer);
    g_buffer = 0;
  }
}

} // namespace PixelUpload
