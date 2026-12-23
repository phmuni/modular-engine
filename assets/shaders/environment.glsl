// The light from around: the sky's (ibl.h), the baked cubemaps', the light probes' and the lightmaps'

// Of the split-sum environment BRDF, the scale and bias, as an analytic fit (Karis, "Physically Based Shading on
// Mobile"): F0 under the same light from everywhere reflects F0 * x + y
vec2 environmentBrdf(float roughness, float NdotV) {
  const vec4 r = roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
  const float a = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
  return vec2(-1.04, 1.04) * a + r.zw;
}

// The same light from everywhere: on the diffuse color, and reflected so that metals are not black
vec3 ambientLight(vec3 color, Surfel s) {
  const vec2 brdf = environmentBrdf(float(s.roughness), float(s.NdotV));
  return color * (vec3(s.albedo) * (1.0 - float(s.metallic)) + vec3(s.f0) * brdf.x + brdf.y) * float(s.occlusion);
}

// The diffuse light a cubemap gives what faces n: its spherical harmonics (sphericalHarmonics.h), summed
vec3 probeIrradiance(uint i, vec3 n) {
#define SH(k) frame.probes.at[i].irradiance[k]
  return max(SH(0) + SH(1) * n.y + SH(2) * n.z + SH(3) * n.x + SH(4) * (n.x * n.y) + SH(5) * (n.y * n.z) +
                 SH(6) * (3.0 * n.z * n.z - 1.0) + SH(7) * (n.x * n.z) + SH(8) * (n.x * n.x - n.y * n.y),
             vec3(0.0));
#undef SH
}

// The light on what faces n, from order 1 spherical harmonics (x the average, yzw its slope along y, z and x). Read as
// a plain slope they go below zero on the side away from a strong light, each color by a different amount, and what
// faces away comes out tinted; this curve has the same average and slope and never does (Geomerics)
float harmonicLight(vec4 c, vec3 n) {
  const float slope = length(c.yzw);
  if (c.x <= 1e-6 || slope <= 1e-6)
    return max(c.x, 0.0);
  const float r = min(0.5 * slope / c.x, 1.0); // how directional: 0 from everywhere alike, 1 a single light
  const float q = clamp(0.5 + 0.5 * dot(c.yzw / slope, n.yzx), 0.0, 1.0);
  const float a = (1.0 - r) / (1.0 + r), p = 1.0 + 2.0 * r;
  return c.x * (a + (1.0 - a) * (p + 1.0) * pow(q, p));
}

// How far inside a box a place is, from 0 at its edge to 1 `blend` in
float insideBox(vec3 at, vec3 low, vec3 high, float blend) {
  const vec3 inside = min(at - low, high - at);
  const float depth = min(inside.x, min(inside.y, inside.z));
  return blend > 1e-4 ? clamp(depth / blend, 0.0, 1.0) : step(0.0, depth);
}

// The baked diffuse light of the light probes around, and in a how much of the light from around it stands for
vec4 probesLight(vec3 at, vec3 n) {
  vec3 sum = vec3(0.0);
  float left = 1.0;
  for (int i = 0; i < frame.lightVolumeCount && left > 0.001; ++i) {
    const vec3 low = frame.volumes[i].low, high = frame.volumes[i].high, points = frame.volumes[i].points;
    const float weight = left * insideBox(at, low, high, frame.volumes[i].blend);
    if (weight <= 0.0)
      continue;
    const vec3 cell = (high - low) / (points - 1.0);
    // Off the surface a little, so a wall leans on the points in front of it rather than on those behind
    const vec3 from = at + n * 0.3 * min(cell.x, min(cell.y, cell.z));
    const vec3 place = clamp((from - low) / cell, vec3(0.0), points - 1.0) + 0.5;
    const vec3 texel = 1.0 / vec3(textureSize(textures3D[nonuniformEXT(frame.volumes[i].light.id)], 0));
#define LAYER(k)                                                                                                       \
  textureLod(textures3D[nonuniformEXT(frame.volumes[i].light.id)],                                                     \
             vec3(place.xy, place.z + float(k) * points.z) * texel, 0.0)
    vec3 light;
    for (int channel = 0; channel < 3; ++channel)
      light[channel] = harmonicLight(LAYER(channel), n);
    for (int k = 0; k < 4 && frame.volumes[i].flickers[k].w > 0.5; ++k)
      light += frame.volumes[i].flickers[k].rgb * harmonicLight(LAYER(3 + k), n);
#undef LAYER
    sum += light * frame.volumes[i].intensity * weight;
    left -= weight;
  }
  return vec4(sum, 1.0 - left);
}

void addSky(int i, float weight, vec3 n, vec3 r, float level, bool needsDiffuse, inout vec3 diffuse,
            inout vec3 reflected) {
  const SkyLightData sky = frame.skies[i];
  if (sky.mode == 0 || weight <= 0.0)
    return;
  vec3 around = vec3(1.0), seen = vec3(1.0);
  if (sky.mode == 2) {
    const mat3 turn = mat3(sky.turn.x, 0.0, -sky.turn.y, 0.0, 1.0, 0.0, sky.turn.y, 0.0, sky.turn.x);
    if (needsDiffuse)
      around = textureLod(samplerCubeOf(sky.irradiance), turn * n, 0.0).rgb;
    seen = textureLod(samplerCubeOf(sky.reflections), turn * r, level).rgb;
  }
  diffuse += around * sky.color * weight;
  reflected += seen * sky.color * weight;
}

// The diffuse light and the reflections around a surface, blended: a cubemap's weight is how far inside its box the
// place is, and the sky fills what is left of 1. A lightmap or light probes give the diffuse light where there are any.
// `reflection`: what the screen has of the reflection, and how sure that is. `specular`: the reflected part.
vec3 environmentLight(Surfel s, uint probes, Lightmap map, vec4 reflection, out vec3 specular) {
  specular = vec3(0.0);
  const bool sky = frame.skies[0].mode != 0 || (frame.skyBlend > 0.0 && frame.skies[1].mode != 0);
  if (!sky && probes == 0xffffffffu && frame.lightVolumeCount == 0 && map.index < 0 && reflection.a <= 0.0)
    return vec3(0.0);
  const vec3 n = vec3(s.normal), toEye = vec3(s.toEye);
  const float roughness = float(s.roughness), NdotV = float(s.NdotV), occlusion = float(s.occlusion);
  // Rough surfaces reflect a direction nearer the normal than the mirror one
  const float smoothness = 1.0 - roughness;
  const vec3 r = normalize(mix(n, reflect(-toEye, n), smoothness * (sqrt(smoothness) + roughness)));
  const float level = roughness * frame.lastReflectionLevel;
  const bool needsDiffuse = map.index < 0;

  vec3 diffuse = vec3(0.0), reflected = vec3(0.0);
  vec4 weights = vec4(0.0);
  float total = 0.0;
  if (probes != 0xffffffffu) {
    for (int k = 0; k < 4; ++k) {
      const uint i = (probes >> (k * 8)) & 255u;
      if (i == 255u)
        break;
      weights[k] = insideBox(s.at, frame.probes.at[i].low, frame.probes.at[i].high, frame.probes.at[i].blend);
      total += weights[k];
    }
    for (int k = 0; k < 4; ++k) {
      if (weights[k] <= 0.0)
        continue;
      const uint i = (probes >> (k * 8)) & 255u;
      const float weight = weights[k] / max(total, 1.0) * frame.probes.at[i].intensity;
      if (needsDiffuse)
        diffuse += probeIrradiance(i, n) * weight;
      vec3 direction = r;
      if (frame.probes.at[i].followsBox == 1) {
        // Where the reflected ray leaves the box, seen from the cubemap's middle: a wall appears where it is
        const vec3 ray = mix(r, vec3(1e-5), lessThan(abs(r), vec3(1e-5)));
        const vec3 ends = max((frame.probes.at[i].high - s.at) / ray, (frame.probes.at[i].low - s.at) / ray);
        direction = s.at + r * max(min(ends.x, min(ends.y, ends.z)), 0.0) - frame.probes.at[i].center;
      }
      reflected += textureLod(texturesCube[nonuniformEXT(frame.probes.at[i].reflections.id)], direction, level).rgb *
                   weight;
    }
  }
  const float skyWeight = 1.0 - min(total, 1.0);
  addSky(0, skyWeight * (1.0 - frame.skyBlend), n, r, level, needsDiffuse, diffuse, reflected);
  addSky(1, skyWeight * frame.skyBlend, n, r, level, needsDiffuse, diffuse, reflected);

  if (map.index >= 0) {
    // Baked for the surface as it is; a normal map's bumps turn toward or away from where the light comes from
    const float bumps =
        max(1.0 + dot(map.direction.rgb, n), 0.0) / max(1.0 + dot(map.direction.rgb, s.flatNormal), 0.05);
    diffuse = map.light.rgb * frame.lightmaps[map.index].intensity * bumps;
  } else if (frame.lightVolumeCount > 0) {
    const vec4 baked = probesLight(s.at, n);
    diffuse = diffuse * (1.0 - baked.a) + baked.rgb;
  }
  reflected = mix(reflected, reflection.rgb, reflection.a);

  const vec2 brdf = textureLod(sampler2DOf(frame.brdf), vec2(NdotV, roughness), 0.0).rg;
  const vec3 mirror = vec3(s.f0) * brdf.x + brdf.y;
  // Occlusion darkens the reflections less (Lagarde)
  const float open = clamp(pow(NdotV + occlusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion, 0.0, 1.0);
  specular = reflected * mirror * open;
  return diffuse * vec3(s.albedo) * (1.0 - float(s.metallic)) * (1.0 - mirror) * occlusion + specular;
}
