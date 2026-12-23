// What a piece of the game's UI is given (systems/ui/uiRenderer.cpp). Its colors have their alpha multiplied in, and
// are blended as they are stored, like a browser does.

#include "textures.glsl"

struct UiVertex {
  vec2 position; // in the UI's pixels, from the top left
  uint color;
  vec2 uv;
};
layout(buffer_reference, scalar) readonly buffer UiVertices { UiVertex at[]; };

struct UiGradient {
  int kind;     // 0 linear, 1 radial, 2 conic
  int repeats;
  vec2 from;    // where it starts, or its center
  vec2 along;   // to where it ends; 1 / its radii; the cosine and sine of its angle
  int stops;
  float positions[UI_STOPS];
  vec4 colors[UI_STOPS];
};
layout(buffer_reference, scalar) readonly buffer UiGradients { UiGradient data; };

layout(push_constant, scalar) uniform Push {
  mat4 toClip;
  UiVertices vertices;
  UiGradients gradient;
  vec2 move;
  Texture picture;
  Texture clip; // how much of each pixel is seen; none: all of it
  float inside; // uiClip.frag: what it draws
} push;
