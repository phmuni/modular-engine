// A PBR metallic-roughness material (glTF), with a height map if it has one

// Steps down the view ray through the height field until it goes under it, then places the hit between the last two
// steps. The frame comes from the screen derivatives of the position and the texture coordinates, so it follows the
// texture's own directions whatever tangents the mesh has (or none). More steps when looking along the surface.
vec2 parallaxUv(Texture heights, float scale, vec2 uv, vec3 normal, vec3 toEye) {
  const vec2 uvX = dFdx(uv), uvY = dFdy(uv);
  const vec3 posX = dFdx(vPosition), posY = dFdy(vPosition);
  const vec3 acrossY = cross(posY, normal), acrossX = cross(normal, posX);
  vec3 alongU = acrossY * uvX.x + acrossX * uvY.x;
  vec3 alongV = acrossY * uvX.y + acrossX * uvY.y;
  const float longest = max(dot(alongU, alongU), dot(alongV, alongV));
  if (longest <= 0.0)
    return uv;
  // Flipped when the picture is (a capture drawn upside down turns the screen's axes around the normal)
  const float turned = dot(posX, acrossY) < 0.0 ? -1.0 : 1.0;
  alongU *= turned * inversesqrt(longest);
  alongV *= turned * inversesqrt(longest);
  const vec3 eye = vec3(dot(toEye, alongU), dot(toEye, alongV), dot(toEye, normal));
  if (eye.z <= 0.0)
    return uv;
  const float layer = 1.0 / floor(mix(32.0, 8.0, eye.z));
  // Past this grazing angle the shift stops growing: the surface would smear across the screen
  const vec2 shift = eye.xy / max(eye.z, 0.2) * scale * layer;
  vec2 at = uv;
  float depth = 0.0;
  float below = 1.0 - textureGrad(heights, at, uvX, uvY).r;
  for (int i = 0; i < 32 && depth < below; ++i) {
    at -= shift;
    depth += layer;
    below = 1.0 - textureGrad(heights, at, uvX, uvY).r;
  }
  // Between the step that went under and the one before it, where the ray crosses the height field
  const vec2 before = at + shift;
  const float under = below - depth;
  const float over = (1.0 - textureGrad(heights, before, uvX, uvY).r) - (depth - layer);
  const float weight = under - over != 0.0 ? under / (under - over) : 0.0;
  return mix(at, before, clamp(weight, 0.0, 1.0));
}

// A material's texture, sharper by the frame's bias. The place of a pixel in it is the same for all of them
#define READ(t) texture(textures2D[nonuniformEXT((t).id)], look.uv, frame.textureBias)

Look readLook() {
  const MaterialData material = draw.material.data;
  Look look;
  look.at = vPosition;
  look.uv = vUv;
  look.flatNormal = normalize(vNormal);
  if ((material.flags & DOUBLE_SIDED) != 0u && !gl_FrontFacing)
    look.flatNormal = -look.flatNormal; // lit as the front
#if !defined(CUSTOM_SURFACE) && !defined(DECAL)
  if (material.heightScale > 0.0)
    look.uv = parallaxUv(material.height, material.heightScale, vUv, look.flatNormal, normalize(frame.eye - vPosition));
#endif

  look.normal = look.flatNormal;
  const vec2 bump = READ(material.normal).rg * 2.0 - 1.0;
  if ((material.flags & HAS_NORMAL_MAP) != 0u && dot(vTangent.xyz, vTangent.xyz) > 0.0) {
    // The tangent made perpendicular to the interpolated normal, the bitangent from their cross
    const vec3 tangent = normalize(vTangent.xyz - look.flatNormal * dot(look.flatNormal, vTangent.xyz));
    const vec3 bitangent = cross(look.flatNormal, tangent) * vTangent.w;
    look.normal = normalize(mat3(tangent, bitangent, look.flatNormal) *
                            vec3(bump, sqrt(max(1.0 - dot(bump, bump), 0.0))));
  }

  const vec4 color = READ(material.diffuse) * material.baseColor;
  look.color = color.rgb;
  look.alpha = color.a;
  const vec2 roughnessMetallic = READ(material.metallicRoughness).gb;
  look.roughness = clamp(material.roughness * roughnessMetallic.x, 0.0, 1.0);
  look.metallic = clamp(material.metallic * roughnessMetallic.y, 0.0, 1.0);
  look.occlusion = 1.0 + material.occlusionStrength * (READ(material.occlusion).r - 1.0);
  look.refraction = material.refraction;
  look.emission = material.emission * toLinear(frame.gammaCorrect, READ(material.emissionMap).rgb);
  return look;
}
