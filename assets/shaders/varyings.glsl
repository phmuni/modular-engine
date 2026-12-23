// What the vertex shaders of surfaces pass to surface.frag. VARYING is `out` in one and `in` in the other.

layout(location = 0) VARYING vec3 vPosition; // in the world
layout(location = 1) VARYING vec3 vNormal;
layout(location = 2) VARYING vec2 vUv;
layout(location = 3) VARYING vec4 vTangent; // xyz along +u, w the bitangent's sign
layout(location = 4) VARYING vec2 vLightmapUv;
layout(location = 5) flat VARYING int vInstance;
#ifdef DECAL
layout(location = 6) VARYING vec4 vDecalColor;
layout(location = 7) VARYING float vDecalHeight; // in its box, from -0.5 to 0.5
#endif
