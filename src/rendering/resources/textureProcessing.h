#pragma once
// Turns decoded images into what the GPU uses directly: a full mip chain, compressed to BC1 (RGB) or BC3 (RGBA) color
// and BC5 (two channels) normal maps where the GPU has them, RGBA otherwise. Compressed results are cached in
// bin/cache/textures, so the first run converts each texture and later runs only read it back, skipping the PNG/JPEG
// decode too.
//
// Everything here runs on any thread.

#include "rendering/resources/decodedImage.h"
#include <functional>
#include <string>

namespace TextureProcessing {

// Adds the mip chain and converts the image to BC1/BC3 (color), BC5 (normals) or RGBA
void prepare(DecodedImage &image);

// Halves `pixels` (tightly packed, `channels` numbers each: uint8_t or float) with a box filter until neither side is
// over `maxSize`, updating width and height; returns how many times it halved. For images larger than the GPU takes.
template <typename T> int shrinkToFit(std::vector<T> &pixels, int &width, int &height, int channels, int maxSize);
// The same from pixels kept elsewhere (a decoder's buffer), without copying them first: the shrunk pixels, or empty
// when they already fit
template <typename T> std::vector<T> shrunkToFit(const T *pixels, int &width, int &height, int channels, int maxSize);

// A ready-to-upload image of `kind` for `key` (a file path, or "model.glb#image3" for embedded ones): from the cache
// if it is newer than `sourceFile`, otherwise decoded with `decode`, prepared, and cached when compressed.
// A normal map that turns out to be grayscale (a height map, as some .mtl files give for `bump`) comes back empty.
DecodedImage load(const std::string &key, const std::string &sourceFile, TextureKind kind,
                  const std::function<DecodedImage()> &decode);
// Only from the cache: false if `key` has no current entry (nothing is decoded)
bool loadCached(const std::string &key, const std::string &sourceFile, TextureKind kind, DecodedImage &image);

} // namespace TextureProcessing
