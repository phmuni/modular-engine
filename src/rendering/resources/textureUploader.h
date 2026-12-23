#pragma once
// Uploads large textures over several frames instead of stalling one, smallest mip level first.
//
// A new texture gets its small levels at once, so it is usable (blurry) right away; each frame then sends up to a
// byte budget of the larger levels, and the texture sharpens as each level completes (gpu::setFirstLevel). Main
// thread only.

#include "rendering/resources/decodedImage.h"
#include <cstddef>

namespace TextureUploader {

// Creates the texture and starts sending `image` (TextureProcessing::prepare is called for one that was not); returns
// at once. Empty images give a 1x1 magenta texture. One larger than the GPU takes is uploaded at a smaller mip level.
gpu::Texture upload(DecodedImage image);
// Sends up to `budgetBytes` of the waiting textures; call once per frame
void pump(size_t budgetBytes);
// Stops sending a texture that is about to be deleted
void cancel(gpu::Texture texture);
// Textures still being sent
size_t pendingCount();

} // namespace TextureUploader
