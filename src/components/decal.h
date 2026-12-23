#pragma once
// Decal: a picture stuck on the surfaces around a place, like dirt, a crack or a poster. It goes down the entity's own
// Y onto the terrain and the models inside its box (including animated ones, bending with their bones; one that moves
// while the game runs takes its part along), following their shape, and is lit as they are. The box is centered on the
// entity, and its Transform turns and stretches it. Games stick them on while they run (bullet holes, blood) with
// Engine::addDecal, which takes these fields too.

#include <glm/glm.hpp>
#include <string>

// How the picture goes on the surface
enum class DecalBlend {
  Lit,      // painted over it by its alpha, with a roughness and a normal map of its own
  Multiply, // darkens what is there (white changes nothing): stains, soot, blood that keeps the surface's look
};

struct Decal {
  std::string texture;   // relative to assets/; none: just the color. Transparent at its borders, for a soft edge.
  std::string normalMap; // likewise
  glm::vec3 color{1.0f}; // times the texture
  float opacity = 1.0f;
  glm::vec2 size{1.0f};   // world units along the entity's X and Z (the picture's right, and its bottom)
  float depth = 1.0f;     // of the box, along the entity's Y: surfaces this near are painted
  float maxAngle = 70.0f; // degrees a surface can be turned away and still be painted
  DecalBlend blend = DecalBlend::Lit;
  float roughness = 0.9f;
  float metallic = 0.0f;

  bool operator==(const Decal &o) const {
    return texture == o.texture && normalMap == o.normalMap && color == o.color && opacity == o.opacity &&
           size == o.size && depth == o.depth && maxAngle == o.maxAngle && blend == o.blend &&
           roughness == o.roughness && metallic == o.metallic;
  }
};
