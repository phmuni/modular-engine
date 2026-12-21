// Writes the 2K texture sets of the scale test level (tools/scale_level/generate.py builds and runs it):
//   textures <output folder> <size> <set name> <kind> <seed> <r> <g> <b>
// kind: 0 stone blocks, 1 floor slabs, 2 plain rough stone, 3 wood planks. Every set tiles.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned hash(int x, int y, unsigned seed) {
  unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}
static float value(int x, int y, unsigned seed) { return (hash(x, y, seed) & 0xffff) / 65535.0f; }
static int wrap(int a, int n) { return ((a % n) + n) % n; }
static float noise(float x, float y, int period, unsigned seed) {
  const int ix = (int)floorf(x), iy = (int)floorf(y);
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  const int x0 = wrap(ix, period), x1 = wrap(ix + 1, period), y0 = wrap(iy, period), y1 = wrap(iy + 1, period);
  const float a = value(x0, y0, seed), b = value(x1, y0, seed), c = value(x0, y1, seed), d = value(x1, y1, seed);
  return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
static float fbm(float u, float v, int period, int octaves, unsigned seed) {
  float sum = 0, weight = 0.5f, total = 0;
  for (int i = 0; i < octaves; ++i, period *= 2, weight *= 0.55f) {
    sum += weight * noise(u * period, v * period, period, seed + (unsigned)i);
    total += weight;
  }
  return sum / total;
}
static unsigned char byte(float v) { return (unsigned char)(fminf(fmaxf(v, 0), 1) * 255 + 0.5f); }

int main(int argc, char **argv) {
  if (argc != 9)
    return 1;
  const int size = atoi(argv[2]), kind = atoi(argv[4]);
  const unsigned seed = (unsigned)atoi(argv[5]);
  const float base[3] = {(float)atof(argv[6]), (float)atof(argv[7]), (float)atof(argv[8])};
  const int rows = kind == 0 ? 6 : kind == 1 ? 2 : kind == 3 ? 8 : 1, columns = kind == 0 ? 3 : kind == 1 ? 2 : 1;
  float *height = malloc(sizeof(float) * (size_t)size * size), *tone = malloc(sizeof(float) * (size_t)size * size);
  unsigned char *out = malloc((size_t)size * size * 3);
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      const float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
      const float rough = fbm(u, v, 8, 7, seed), broad = fbm(u, v, 3, 3, seed + 50);
      float h = 0.7f + 0.3f * rough, t = 0.75f + 0.35f * (broad - 0.5f) + 0.3f * (rough - 0.5f);
      if (kind != 2) {
        const float warp = 0.012f * (fbm(u, v, 6, 3, seed + 90) - 0.5f);
        const float gv = (v + warp) * rows;
        const int row = wrap((int)floorf(gv), rows);
        const float gu = (u + warp) * columns + (row % 2 ? 0.5f : 0.0f);
        const int column = wrap((int)floorf(gu), columns);
        const float fu = gu - floorf(gu), fv = gv - floorf(gv);
        const float edge = fminf(fminf(fu, 1 - fu) / columns, fminf(fv, 1 - fv) / rows); // to the joint, in the tile
        const float joint = fminf(edge / 0.008f, 1.0f);
        h = h * (0.35f + 0.65f * joint) * (0.85f + 0.15f * value(column, row, seed + 7));
        t *= (0.55f + 0.45f * joint) * (0.8f + 0.4f * value(column, row, seed + 9));
      }
      height[(size_t)y * size + x] = h;
      tone[(size_t)y * size + x] = t;
    }
  char path[1024];
  for (size_t i = 0; i < (size_t)size * size; ++i)
    for (int c = 0; c < 3; ++c)
      out[i * 3 + c] = byte(base[c] * tone[i]);
  snprintf(path, sizeof path, "%s/%s_color.jpg", argv[1], argv[3]);
  if (!stbi_write_jpg(path, size, size, 3, out, 90))
    return 1;
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      const float dx = height[(size_t)y * size + wrap(x + 1, size)] - height[(size_t)y * size + wrap(x - 1, size)];
      const float dy = height[(size_t)wrap(y + 1, size) * size + x] - height[(size_t)wrap(y - 1, size) * size + x];
      const float nx = -dx * 6, ny = dy * 6, length = sqrtf(nx * nx + ny * ny + 1);
      unsigned char *p = out + ((size_t)y * size + x) * 3;
      p[0] = byte(nx / length * 0.5f + 0.5f);
      p[1] = byte(ny / length * 0.5f + 0.5f);
      p[2] = byte(1 / length * 0.5f + 0.5f);
    }
  snprintf(path, sizeof path, "%s/%s_normal.jpg", argv[1], argv[3]);
  if (!stbi_write_jpg(path, size, size, 3, out, 92))
    return 1;
  for (size_t i = 0; i < (size_t)size * size; ++i) { // occlusion, roughness, metallic
    out[i * 3] = byte(0.4f + 0.6f * height[i]);
    out[i * 3 + 1] = byte(1.05f - 0.35f * height[i]);
    out[i * 3 + 2] = 0;
  }
  snprintf(path, sizeof path, "%s/%s_orm.jpg", argv[1], argv[3]);
  return stbi_write_jpg(path, size, size, 3, out, 90) ? 0 : 1;
}
