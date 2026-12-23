// The ground (see terrainRenderer.h): TerrainData of its .cpp

// Each: its corner, and how far it is to the next one, in samples
layout(buffer_reference, scalar) readonly buffer Squares { vec3 at[]; };

struct TerrainData {
  Squares squares;
  vec3 corner; // in the world; y where it is flat
  float spacing; // of its samples
  vec2 eye;
  float away;      // how far the eye is above or below all of it
  float reach;     // where the first level of detail begins to go
  float height;    // from the lowest it can be to the highest
  float samples;   // to a side
  float lastLevel; // of detail
  Texture heights;
  Texture weights; // how much there is of each layer
  Texture colors;
  Texture normals;
  vec4 layers[4]; // color, roughness
  vec4 tiles;     // how many times each repeats in a world unit
};
layout(buffer_reference, scalar) readonly buffer Terrain { TerrainData data; };
#define terrain Terrain(draw.extra).data
