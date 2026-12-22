#pragma once
// Texture uploads that do not wait for the GPU.
//
// glTexSubImage* straight from client memory into a texture the GPU is still drawing with makes some drivers (Apple's
// OpenGL) hold the CPU until the frames in flight are done with it: several milliseconds for a few megabytes. Copying
// the bytes into a new pixel unpack buffer first lets the driver queue the copy into the texture behind those frames
// instead. Main thread only.
//
//   const void *pixels = PixelUpload::stage(data, bytes);   // binds the buffer; pass `pixels` as the data pointer
//   glTexSubImage2D(..., pixels);
//   PixelUpload::done();                                    // unbinds it

#include <glad/glad.h>

#include <cstddef>

namespace PixelUpload {

// Copies `bytes` of `data` into the upload buffer and leaves it bound to GL_PIXEL_UNPACK_BUFFER; returns the pointer
// argument the next glTexSubImage* / glCompressedTexSubImage* call takes (offset 0 of the buffer). Several calls may
// read one staging: a byte further in is reinterpret_cast<const void *>(uintptr_t(offset)).
const void *stage(const void *data, size_t bytes);
// One staging at a time, and with no unpack buffer of the caller's bound: done() leaves none, it does not restore one.
// Unbinds the upload buffer, so other uploads read client memory again
void done();

} // namespace PixelUpload
