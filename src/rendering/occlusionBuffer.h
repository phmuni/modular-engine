#pragma once
// A software occlusion buffer: a small depth image the CPU draws large occluders into each frame, and a test that says
// whether a box is certainly hidden behind them. The whole thing is arithmetic, so it can be tested alone, and
// its answer is there in the same frame, before anything is sent to the GPU.
//
// What is stored is "nearness", q = 1 / (distance along the view), which is linear across a triangle on the screen. A
// pixel holds the nearness its occluders are certain to reach over the whole pixel (the smallest within it, from the
// triangle's slope), or nothing where no occluder covers the pixel's center. The test is conservative in the ways that
// matter: back faces and clipped parts occlude nothing, a box that reaches the near plane is never culled, the box's
// pixels are widened by one in every direction before they are compared, and a coarser level holding the smallest
// nearness of its pixels answers for a big box. What it does not cover: two occluders whose silhouettes leave a gap
// narrower than a pixel of this buffer between them (about 0.3% of the screen's width) may hide what shows through it.

#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

class OcclusionBuffer {
public:
  // The buffer's longer side in pixels; the shorter follows the view's aspect ratio
  static constexpr int kLongSide = 320;

  // Starts a frame for a perspective camera (false for anything else, which has no occlusion): clears the buffer,
  // sized for `aspect`, and keeps the matrices. Triangles nearer than `nearPlane` (view distance) are cut off.
  bool begin(const glm::mat4 &view, const glm::mat4 &projection, float nearPlane);

  // Draws the front faces of the triangles of `positions`/`indices` (model space, three indices per triangle) moved by
  // `model`. A model matrix that mirrors (negative determinant) draws nothing: its winding is unreliable. Returns the
  // number of triangles that reached the buffer.
  int addTriangles(const glm::mat4 &model, const std::vector<glm::vec3> &positions,
                   const std::vector<uint32_t> &indices);

  // Ends the drawing: the coarser levels the tests use
  void finish();

  // True when everything of a box (its eight corners, in world space) is behind the occluders drawn
  bool isBoxOccluded(const glm::vec3 corners[8]) const;

  int width() const { return m_width; }
  int height() const { return m_height; }
  bool active() const { return m_active; }
  // The pixels covered by something, as a share of the buffer
  float coverage() const;
  // The buffer as 8-bit RGBA, row 0 at the top of the screen: grey brighter the nearer the occluder, dark blue where
  // nothing covers
  void debugImage(std::vector<uint8_t> &rgba) const;

private:
  struct Level {
    int width = 0, height = 0;
    std::vector<float> nearness; // the smallest of the pixels below; kEmpty when any is empty
  };
  static constexpr float kEmpty = -3.0e38f;

  void drawTriangle(const glm::dvec3 &a, const glm::dvec3 &b, const glm::dvec3 &c);

  bool m_active = false;
  int m_width = 0, m_height = 0;
  float m_near = 0.1f;
  glm::mat4 m_view{1.0f};
  glm::mat4 m_projection{1.0f};
  std::vector<Level> m_levels; // 0 is the full buffer; kept between frames, the first m_levelCount in use
  int m_levelCount = 0;
  float m_coverage = 0.0f;
  std::vector<glm::vec3> m_viewVertices;
  std::vector<glm::dvec3> m_projected; // of those in front of the near plane: buffer pixels, and 1 / distance
};
