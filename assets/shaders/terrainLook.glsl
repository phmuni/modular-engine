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
    const ivec2 at = ivec2(floor(place)), last = ivec2(terrain.samples) - 1;
    float h[16];
    for (int i = 0; i < 16; ++i)
      h[i] = texelFetch(sampler2DOf(terrain.heights), clamp(at + ivec2(i & 3, i >> 2) - 1, ivec2(0), last), 0).r;
    left = mix(mix(h[4], h[5], part.x), mix(h[8], h[9], part.x), part.y);
    right = mix(mix(h[6], h[7], part.x), mix(h[10], h[11], part.x), part.y);
    back = mix(mix(h[1], h[2], part.x), mix(h[5], h[6], part.x), part.y);
    front = mix(mix(h[9], h[10], part.x), mix(h[13], h[14], part.x), part.y);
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
  look.color = vec3(0.0);
  look.roughness = 0.0;
  vec2 bumps = vec2(0.0);
  for (int i = 0; i < 4; ++i) {
    const vec3 place = vec3(vPosition.xz * terrain.tiles[i] * vec2(1.0, -1.0), float(i));
    look.color += weights[i] * texture(sampler2DArrayOf(terrain.colors), place, frame.textureBias).rgb *
                  terrain.layers[i].rgb;
    bumps += weights[i] * (texture(sampler2DArrayOf(terrain.normals), place, frame.textureBias).rg * 2.0 - 1.0);
    look.roughness += weights[i] * terrain.layers[i].a;
  }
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
