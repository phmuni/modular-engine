#pragma once
// Turns decoded images into what the GPU uses directly: a full mip chain, compressed to BC1 (RGB) or BC3 (RGBA) color
// when the GPU supports S3TC, and normal maps to BC5 (two channels, part of OpenGL 3). Compressed results are cached in
// bin/cache/textures, so the first run converts each texture and later runs only read it back, skipping the PNG/JPEG
// decode too.
//
// Everything here except detectSupport runs on any thread.

#include "rendering/resources/decodedImage.h"
#include <functional>
#include <string>

namespace TextureProcessing {

// Checks for S3TC; call once on the main thread with the OpenGL context current. Until then color textures are not
// compressed.
void detectSupport();

// Adds the mip chain to an 8-bit image and converts it to BC1/BC3 (color) or BC5 (normals) when compression is on.
// Other images are left alone, and the GPU builds their mipmaps on upload.
void prepare(DecodedImage &image);

// Halves `pixels` (tightly packed, `channels` components of `type`: GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT or GL_FLOAT)
// with a box filter until neither side is over `maxSize`, updating width and height; returns how many times it halved.
// Used for images larger than the GPU takes (GL_MAX_TEXTURE_SIZE), which would otherwise fail to upload.
int shrinkToFit(std::vector<uint8_t> &pixels, int &width, int &height, int channels, GLenum type, int maxSize);
// The same from pixels kept elsewhere (a decoder's buffer), without copying them first: the shrunk pixels, or empty
// when they already fit
std::vector<uint8_t> shrunkToFit(const uint8_t *pixels, int &width, int &height, int channels, GLenum type,
                                 int maxSize);

// A ready-to-upload image of `kind` for `key` (a file path, or "model.glb#image3" for embedded ones): from the cache
// if it is newer than `sourceFile`, otherwise decoded with `decode`, prepared, and cached when compressed.
// A normal map that turns out to be grayscale (a height map, as some .mtl files give for `bump`) comes back empty.
DecodedImage load(const std::string &key, const std::string &sourceFile, TextureKind kind,
                  const std::function<DecodedImage()> &decode);
// Only from the cache: false if `key` has no current entry (nothing is decoded)
bool loadCached(const std::string &key, const std::string &sourceFile, TextureKind kind, DecodedImage &image);

} // namespace TextureProcessing
