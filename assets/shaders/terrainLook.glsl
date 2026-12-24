// The ground's paint: its layers, by how much there is of each, and its normal from the heights

float terrainNoise(vec2 p) {
  const vec2 cell = floor(p), f = fract(p), s = f * f * (3.0 - 2.0 * f), k = vec2(127.1, 311.7);
  const vec4 corners = fract(sin(vec4(dot(cell, k), dot(cell + vec2(1, 0), k), dot(cell + vec2(0, 1), k),
                                      dot(cell + 1.0, k))) * 43758.5453);
  return mix(mix(corners.x, corners.y, s.x), mix(corners.z, corners.w, s.x), s.y);
}

// From the heights around, farther apart the farther away, so that it does not sparkle
vec3 terrainNormal(vec2 uv) {
  const float lod = max(textureQueryLod(sampler2DOf(terrain.heights), uv).y, 0.0), apart = exp2(lod);
  float left, right, back, front;
  if (lod <= 0.0) {
    // Up close, between the samples to the bit: what the GPU's own reading rounds to would show as rings
    const vec2 place = uv * terrain.samples - 0.5, part = fract(place);
    const vec2 at = floor(place), one = vec2(1.0 / terrain.samples, 0.0), corner = at * one.x;
    // The 4 by 4 around, by fours (each w z, and x y in the row after)
    const vec4 a = textureGather(sampler2DOf(terrain.heights), corner);
    const vec4 b = textureGather(sampler2DOf(terrain.heights), corner + 2.0 * one.xy);
    const vec4 c = textureGather(sampler2DOf(terrain.heights), corner + 2.0 * one.yx);
    const vec4 d = textureGather(sampler2DOf(terrain.heights), corner + 2.0 * one.xx);
    left = mix(mix(a.x, a.y, part.x), mix(c.w, c.z, part.x), part.y);
    right = mix(mix(b.x, b.y, part.x), mix(d.w, d.z, part.x), part.y);
    back = mix(mix(a.z, b.w, part.x), mix(a.y, b.x, part.x), part.y);
    front = mix(mix(c.z, d.w, part.x), mix(c.y, d.x, part.x), part.y);
  } else {
    const vec2 off = vec2(apart / terrain.samples, 0.0);
    left = textureLod(sampler2DOf(terrain.heights), uv - off.xy, lod).r;
    right = textureLod(sampler2DOf(terrain.heights), uv + off.xy, lod).r;
    back = textureLod(sampler2DOf(terrain.heights), uv - off.yx, lod).r;
    front = textureLod(sampler2DOf(terrain.heights), uv + off.yx, lod).r;
  }
  return normalize(
      vec3((left - right) * terrain.height, 2.0 * apart * terrain.spacing, (back - front) * terrain.height));
}

Look readLook() {
  Look look;
  look.at = vPosition;
  look.uv = vUv;
  look.flatNormal = terrainNormal(vUv);
  vec4 weights = texture(sampler2DOf(terrain.weights), vUv);
  weights /= max(weights.x + weights.y + weights.z + weights.w, 1e-3);
  TerrainData ground = terrain;
  const vec2 across = vPosition.xz * vec2(1.0, -1.0);
  // Written out: in a loop each read would wait for the one before it
#define GROUND_PLACE(i) vec3(across * ground.tiles[i], float(i))
#define GROUND_COLOR(i) (texture(sampler2DArrayOf(ground.colors), GROUND_PLACE(i), frame.textureBias).rgb * ground.layers[i].rgb)
#define GROUND_BUMP(i) (texture(sampler2DArrayOf(ground.normals), GROUND_PLACE(i), frame.textureBias).rg * 2.0 - 1.0)
  look.color = weights.x * GROUND_COLOR(0) + weights.y * GROUND_COLOR(1) + weights.z * GROUND_COLOR(2) + weights.w * GROUND_COLOR(3);
  const vec2 bumps = weights.x * GROUND_BUMP(0) + weights.y * GROUND_BUMP(1) + weights.z * GROUND_BUMP(2) + weights.w * GROUND_BUMP(3);
  look.roughness = dot(weights, vec4(ground.layers[0].a, ground.layers[1].a, ground.layers[2].a, ground.layers[3].a));
#undef GROUND_PLACE
#undef GROUND_COLOR
#undef GROUND_BUMP
  // Uneven, so that large ground is not flat paint, and what repeats shows less
  look.color *= 0.86 + 0.16 * terrainNoise(vPosition.xz * 0.9) + 0.12 * terrainNoise(vPosition.xz * 0.07);
  look.normal = normalize(look.flatNormal + vec3(bumps.x, 0.0, -bumps.y));
  look.alpha = 1.0;
  look.metallic = 0.0;
  look.occlusion = 1.0;
  look.refraction = 0.0;
  look.emission = vec3(0.0);
  return look;
}
