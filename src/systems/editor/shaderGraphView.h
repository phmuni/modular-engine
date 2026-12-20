#pragma once
// The Shader Graph window's state (editor/shaderGraphWindow.cpp): the graph file open in it, the canvas view, what is
// being dragged, and what was last sent to the renderer as the live preview. No ImGui here, so tests can reach it.

#include "rendering/resources/shaderGraph.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <string>

struct ShaderGraphView {
  std::string asset; // the file open ("shaders/water.shadergraph.json"), "" when none
  ShaderGraph graph;
  std::string savedJson; // the file as last read or written: the graph is dirty while it differs

  // The canvas: a point of the graph is at origin + (point + pan) * zoom
  glm::vec2 pan{0.0f};
  float zoom = 1.0f;
  bool frameAll = true; // fit the nodes in the canvas on the next draw
  int selected = 0;     // a node, 0 none

  // A link being drawn from a port (an output, or an input not connected)
  int dragNode = 0, dragPort = -1;
  bool dragFromOutput = true;
  bool movingNode = false;

  // The Add menu: where the node goes and the port a link was dropped from (none: dragPort -1)
  glm::vec2 addAt{0.0f};
  int addNode = 0, addPort = -1;
  bool addFromOutput = true;
  char search[64] = {};

  // The compiled text and what the renderer runs (the live preview, sent a few times a second at most)
  std::string code, error;
  int errorNode = 0;
  bool usesTime = false;
  std::string previewError; // the renderer refused the last text sent (kept until other text is sent)
  std::string sentCode;
  double sentAt = -1.0;
  uint32_t previewMaterial = 0; // the sphere's material when no selected entity uses the graph

  // The undo step's state before this frame's change
  std::string before;
  bool beforeDirty = false;

  // A question the window asks
  enum class Ask { None, Close, Open, ReplaceExport };
  Ask ask = Ask::None;
  std::string next; // the file an Open asked for, or the GLSL file an export would replace

  bool isOpen() const { return !asset.empty(); }
  std::string json() const { return shaderGraphToJson(graph); }
  bool dirty() const { return isOpen() && json() != savedJson; }
};
