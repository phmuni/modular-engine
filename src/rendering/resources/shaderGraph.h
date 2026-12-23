#pragma once
// Shader graphs: a custom surface shader made of nodes (`*.shadergraph.json`) instead of GLSL text. A graph compiles to
// the same text a `.glsl` surface shader has (see customShader.h), so it runs, reloads and takes material values the
// same way. This header is the part without the GPU or ImGui: the nodes it knows, the file, and the compiler.
//
// The output node's inputs say what the graph changes; one not connected keeps what the material gives:
//   Base Color, Alpha, Emission, Metallic, Roughness, Occlusion, Normal (world space), Refraction  -> surface()
//   Alpha Clip (a threshold: the surface is cut where Alpha is below it)                           -> surface()
//   Vertex Offset (world space, added to the vertex position)                                       -> vertex()
// A node's value is computed in each stage that needs it; nodes that read what only the pixel has (the view
// direction, the material's values, Fresnel) cannot feed Vertex Offset.

#include <glm/glm.hpp>
#include <string>
#include <vector>

struct ShaderGraphNode {
  int id = 0;
  std::string kind;              // a ShaderGraphSpec kind ("add", "texture", "output"...)
  glm::vec2 position{0.0f};      // on the canvas
  std::vector<glm::vec4> inputs; // the value of each input while it is not connected (as many as the spec's inputs)
  glm::vec4 value{0.0f};         // constants and parameters: the value (a parameter's default)
  std::string name;              // parameters and textures: the parameter the material sets
  int option = 0;                // parameters: the type (ShaderGraphParamType)
};

struct ShaderGraphLink {
  int fromNode = 0, fromPort = 0; // an output
  int toNode = 0, toPort = 0;     // an input (at most one link each)
};

struct ShaderGraph {
  std::vector<ShaderGraphNode> nodes;
  std::vector<ShaderGraphLink> links;
  bool blend = false;      // drawn in the transparent pass (`#pragma blend`)
  bool castShadows = true; // false: `#pragma noshadow`
  int nextId = 1;

  ShaderGraphNode *find(int id);
  const ShaderGraphNode *find(int id) const;
  // The link into an input (null when it is not connected)
  const ShaderGraphLink *linkInto(int node, int port) const;
  // Adds a node of a known kind with its spec's input values, returns its id (0 for an unknown kind)
  int add(const std::string &kind, glm::vec2 position);
  // Removes a node and its links (never the output node)
  void remove(int id);
  // Connects an output to an input, replacing what that input had; false (nothing changes) when it would make a loop,
  // the ports do not exist, or it joins a node to itself
  bool connect(int fromNode, int fromPort, int toNode, int toPort);
  void disconnect(int toNode, int toPort);
  // Whether the value of `from` depends on `on` (through links), or they are the same node
  bool dependsOn(int from, int on) const;
};

enum class ShaderGraphParamType { Float = 0, Vector2, Vector3, Color };

// A port: its name and its size (1 float .. 4 vec4; 0: as wide as the widest of the node's sized-0 inputs). An input
// named "UV" that is not connected reads the mesh's texture coordinates.
struct ShaderGraphPort {
  const char *name;
  int size;
  glm::vec4 value{0.0f}; // an input's value while not connected, when the node is new
};

struct ShaderGraphSpec {
  const char *kind;
  const char *title;
  const char *category; // the Add menu's group
  std::vector<ShaderGraphPort> inputs;
  std::vector<ShaderGraphPort> outputs;
  bool pixelOnly = false;  // reads what only the pixel stage has
  bool vertexOnly = false; // reads what only the vertex stage has
  const char *help = "";
};

// Every node kind, in the Add menu's order; the output node is "output"
const std::vector<ShaderGraphSpec> &shaderGraphSpecs();
const ShaderGraphSpec *shaderGraphSpec(const std::string &kind);
// The size of a node's output port in this graph (a sized-0 port follows its inputs, a parameter its type)
int shaderGraphOutputSize(const ShaderGraph &graph, const ShaderGraphNode &node, int port);

// A new graph: the output node alone (Base Color left to the material)
ShaderGraph defaultShaderGraph();

// The file. Reading is forgiving: unknown nodes are left out with their links, missing values take the spec's.
std::string shaderGraphToJson(const ShaderGraph &graph);
bool shaderGraphFromJson(const std::string &text, ShaderGraph &graph, std::string &error);

struct ShaderGraphCompile {
  std::string code;      // the surface shader text (empty when it cannot be made)
  std::string error;     // why not (empty when it compiled)
  int errorNode = 0;     // the node the error is about, 0 when none
  bool usesTime = false; // the shader changes with time (a preview of it is drawn again every frame)
};
// `label` goes in the header comment (the file the graph came from)
ShaderGraphCompile compileShaderGraph(const ShaderGraph &graph, const std::string &label = "");

bool isShaderGraphPath(const std::string &path);
