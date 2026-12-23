#include "rendering/hdrReader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

namespace HdrReader {
namespace {

// Buffered reads: a byte at a time through the C library would be one locked call per byte of an 8K sky
class Input {
public:
  explicit Input(const std::string &path) : m_file(std::fopen(path.c_str(), "rb")) {}
  ~Input() {
    if (m_file)
      std::fclose(m_file);
  }
  Input(const Input &) = delete;
  Input &operator=(const Input &) = delete;
  bool open() const { return m_file != nullptr; }
  int get() {
    if (m_pos == m_len && !refill())
      return EOF;
    return m_buffer[m_pos++];
  }
  bool read(uint8_t *dst, size_t count) {
    while (count > 0) {
      if (m_pos == m_len && !refill())
        return false;
      const size_t n = std::min(count, m_len - m_pos);
      std::memcpy(dst, m_buffer + m_pos, n);
      m_pos += n;
      dst += n;
      count -= n;
    }
    return true;
  }

private:
  bool refill() {
    m_pos = 0;
    m_len = std::fread(m_buffer, 1, sizeof(m_buffer), m_file);
    return m_len > 0;
  }
  FILE *m_file = nullptr;
  uint8_t m_buffer[1 << 16];
  size_t m_pos = 0, m_len = 0;
};

bool readLine(Input &in, std::string &line) {
  line.clear();
  for (int c = in.get(); c != EOF; c = in.get()) {
    if (c == '\n')
      return true;
    if (line.size() > 4096)
      return false;
    line.push_back(static_cast<char>(c));
  }
  return !line.empty();
}

// One scanline of RGBE into `rgbe` (width * 4 bytes): new-style run-length encoded, or flat
bool readScanline(Input &in, int width, std::vector<uint8_t> &rgbe) {
  uint8_t head[4];
  if (!in.read(head, 4))
    return false;
  const bool encoded = width >= 8 && width < 32768 && head[0] == 2 && head[1] == 2 && (head[2] & 0x80) == 0;
  if (!encoded) {
    std::memcpy(rgbe.data(), head, 4);
    return in.read(rgbe.data() + 4, static_cast<size_t>(width - 1) * 4);
  }
  if (((head[2] << 8) | head[3]) != width)
    return false;
  for (int channel = 0; channel < 4; ++channel) {
    int x = 0;
    while (x < width) {
      const int count = in.get();
      if (count == EOF || count == 0)
        return false;
      if (count > 128) {
        const int run = count - 128;
        const int value = in.get();
        if (value == EOF || x + run > width)
          return false;
        for (int i = 0; i < run; ++i)
          rgbe[static_cast<size_t>(x++) * 4 + channel] = static_cast<uint8_t>(value);
      } else {
        if (x + count > width)
          return false;
        for (int i = 0; i < count; ++i) {
          const int value = in.get();
          if (value == EOF)
            return false;
          rgbe[static_cast<size_t>(x++) * 4 + channel] = static_cast<uint8_t>(value);
        }
      }
    }
  }
  return true;
}

} // namespace

int shrinkFactor(int width, int height, int maxWidth, int maxSize) {
  const int widthLimit = std::max(1, maxSize > 0 ? std::min(maxWidth, maxSize) : maxWidth);
  // A panorama is twice as wide as high: the height is held to the width's limit too, so a header that claims a tall
  // image cannot ask for more than a square of it
  const int heightLimit = std::max(1, maxSize > 0 ? std::min(maxSize, widthLimit) : widthLimit);
  int factor = 1;
  while (width / factor > widthLimit || height / factor > heightLimit)
    ++factor;
  return factor;
}

bool read(const std::string &path, int maxWidth, int maxSize, Image &out) {
  out = Image{};
  auto input = std::make_unique<Input>(path); // its buffer is too large for a worker thread's stack
  Input &in = *input;
  if (!in.open())
    return false;
  std::string line;
  if (!readLine(in, line) || (line != "#?RADIANCE" && line != "#?RGBE"))
    return false;
  // Header lines up to an empty one; only the RGBE format is read
  while (true) {
    if (!readLine(in, line))
      return false;
    if (line.empty())
      break;
    if (line.rfind("FORMAT=", 0) == 0 && line != "FORMAT=32-bit_rle_rgbe")
      return false;
  }
  int width = 0, height = 0;
  char tail = 0;
  if (!readLine(in, line) || std::sscanf(line.c_str(), "-Y %d +X %d%c", &height, &width, &tail) != 2 || width <= 0 ||
      height <= 0 || width > 65536 || height > 65536)
    return false;

  const int factor = shrinkFactor(width, height, maxWidth, maxSize);
  const int outWidth = std::max(1, width / factor), outHeight = std::max(1, height / factor);
  Image image;
  image.width = outWidth;
  image.height = outHeight;
  image.sourceWidth = width;
  image.sourceHeight = height;
  image.factor = factor;
  image.rgb.assign(static_cast<size_t>(outWidth) * outHeight * 3, 0.0f);

  std::vector<uint8_t> rgbe(static_cast<size_t>(width) * 4);
  std::vector<double> sum(static_cast<size_t>(outWidth) * 3, 0.0);
  // A side shorter than one block (a 4-row sky shrunk by 9) makes one pixel of what there is
  const int usedWidth = std::min(outWidth * factor, width);
  int rowsInBlock = 0;
  for (int y = 0; y < height; ++y) {
    if (!readScanline(in, width, rgbe))
      return false;
    const int outRow = y / factor;
    if (outRow >= outHeight)
      continue; // the rows past the last whole block
    for (int x = 0; x < usedWidth; ++x) {
      const uint8_t *p = &rgbe[static_cast<size_t>(x) * 4];
      if (p[3] == 0)
        continue;
      const float f = std::ldexp(1.0f, p[3] - (128 + 8));
      double *s = &sum[static_cast<size_t>(x / factor) * 3];
      s[0] += p[0] * f;
      s[1] += p[1] * f;
      s[2] += p[2] * f;
    }
    ++rowsInBlock;
    if (rowsInBlock == factor || y == height - 1) {
      // Top row of the file first: stored from the bottom, as stb_image does with the vertical flip
      float *dst = &image.rgb[static_cast<size_t>(outHeight - 1 - outRow) * outWidth * 3];
      for (int ox = 0; ox < outWidth; ++ox) {
        const int columns = std::min(factor, usedWidth - ox * factor);
        const double count = static_cast<double>(columns) * rowsInBlock;
        for (int c = 0; c < 3; ++c) {
          const double value = sum[static_cast<size_t>(ox) * 3 + c];
          dst[ox * 3 + c] = count == 1.0 ? static_cast<float>(value) : static_cast<float>(value / count);
        }
      }
      std::fill(sum.begin(), sum.end(), 0.0);
      rowsInBlock = 0;
    }
  }
  out = std::move(image);
  return true;
}

} // namespace HdrReader
