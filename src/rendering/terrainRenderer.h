#pragma once
// Draws Terrains (see components/terrain.h): squares of one small grid, small and close together near the camera, wide
// far away, whose corners the vertex shader (the TERRAIN variant of the lit one) lifts to the heights in a texture. A
// corner slides to the place it has in the coarser grid as it gets farther, so the detail changes without popping and
// squares of different sizes meet without gaps. Main thread only.

#include "foundation/ecs/componentManager.h"
#include <array>
#include <cstdint>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

class Renderer;
class Shader;
struct Terrain;

class TerrainRenderer {
public:
  // What a pass sees: the detail is for `eye`, which every pass of a frame shares, so shadows fit what is drawn
  struct View {
    glm::vec3 eye{0.0f};
    const glm::vec4 *frustum = nullptr; // six planes
    float detail = 1.0f;                // 1 over the LOD bias: higher is finer
  };

  // Brings the textures up to the components (creating, updating, letting go). Before the frame's passes.
  void update(ComponentManager &componentManager);
  bool empty() const { return m_terrains.empty(); }
  // Draws every terrain with the TERRAIN shader, in use and set up but for the terrain's own uniforms. `depthOnly`: no
  // paint (a shadow pass).
  void draw(Shader &shader, Renderer &renderer, ComponentManager &componentManager, const View &view, bool depthOnly);
  // A number that changes when what casts a shadow within a sphere does (0: nothing there)
  uint64_t shadowHash(ComponentManager &componentManager, const glm::vec3 &center, float radius) const;
  int squaresDrawn() const { return m_squares; } // by the last draw

  void shutdown();

private:
  static constexpr int kGrid = 32;        // quads along a square's side
  static constexpr int kLayerSize = 1024; // texels along a layer's

  struct Ground {
    uint64_t edit = 0;
    int samples = 0;
    GLuint heights = 0, weights = 0, colors = 0, normals = 0;
    std::string layerKey; // the images in colors and normals
    // The lowest and highest sample of each square, by level: level 0 has kGrid quads to a side, the last is one square
    std::vector<std::vector<glm::u16vec2>> bounds;
    bool seen = false;
  };
  std::unordered_map<Entity, Ground> m_terrains;
  GLuint m_vao = 0, m_vertices = 0, m_indices = 0;
  int m_squares = 0;

  static void release(Ground &ground);
  void makeGrid();
  void uploadData(Ground &ground, const Terrain &terrain);
  void uploadLayers(Ground &ground, const Terrain &terrain);
};
