#pragma once
// A Radiance .hdr reader that shrinks as it reads: one scanline at a time, averaging square blocks of pixels, so an 8K
// sky never sits in memory as floats (about 400 MB) when the sky lighting has use for a small part of that.

#include <string>
#include <vector>

namespace HdrReader {

struct Image {
  int width = 0;  // after the shrink
  int height = 0;
  int sourceWidth = 0;
  int sourceHeight = 0;
  int factor = 1;         // each pixel is the average of factor x factor source pixels
  std::vector<float> rgb; // width * height * 3, the bottom row first (as stb_image gives it with the flip on)
};

// The block size that brings a w x h image within maxWidth wide and maxSize on each side (at least 1)
int shrinkFactor(int width, int height, int maxWidth, int maxSize);

// Reads `path` if it is a Radiance file it understands: RGBE pixels, flat or in the new run-length encoding, laid out
// "-Y height +X width" (the usual one). False, with `out` left empty, for anything else (the caller falls back to
// another decoder). Values are as stb_image gives them: mantissa * 2^(exponent - 136), 0 for exponent 0.
bool read(const std::string &path, int maxWidth, int maxSize, Image &out);

} // namespace HdrReader
