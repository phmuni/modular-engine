// The model's surface along the pixel's ray, from the three pictures

const float VIEWS = float(IMPOSTOR_VIEWS);

Look readLook() {
  const MaterialData material = draw.material.data;
  const vec3 ray = normalize(vRay);
  vec4 color = vec4(0.0);
  vec3 emitted = vec3(0.0), normals = vec3(0.0);
  float distances = 0.0;
  for (int i = 0; i < 3; ++i) {
    if (vWeights[i] <= 0.0)
      continue;
    const vec3 axis = vViews[i].xyz;
    const int number = int(vViews[i].w + 0.5);
    const vec2 cell = vec2(number % IMPOSTOR_VIEWS, number / IMPOSTOR_VIEWS);
    const vec3 side = normalize(vec3(axis.z, 0.0, -axis.x)), up = cross(axis, side);
    const vec3 reach = vec3(dot(box.extent, abs(side)), dot(box.extent, abs(up)), dot(box.extent, abs(axis)));
    const float start = dot(vEye, axis), along = min(dot(ray, axis), -0.05);

    // Where the ray meets the plane through the model's middle, then, with the depth found there, the surface. From the
    // blurred pictures to the sharp ones, so a part away from the middle is found from the empty space the ray first
    // meets.
    float travel = -start / along;
    vec3 point = vEye + ray * travel;
    vec2 at = vec2(dot(point, side), dot(point, up)) / reach.xy;
    const vec2 scale = vec2((0.5 - IMPOSTOR_PADDING) / VIEWS), middle = (cell + 0.5) / VIEWS;
    const vec2 dx = dFdx(at) * scale, dy = dFdy(at) * scale;
    // One look is enough for a model a few pixels across, and where only depth is written
#ifdef PREPASS
    const bool once = true;
#else
    const bool once = max(length(dx), length(dy)) * VIEWS > 0.03;
#endif
    for (int blur = once ? 1 : 3; blur >= 0; blur -= 2) {
      const vec2 uv = middle + clamp(at, vec2(-1.1), vec2(1.1)) * scale;
      const float covered = textureLod(material.diffuse, uv, float(blur)).a;
      const float depth = textureLod(material.normal, uv, float(blur)).a;
      if (covered < 0.02)
        continue;
      travel = ((depth / covered * 2.0 - 1.0) * reach.z - start) / along;
      point = vEye + ray * travel;
      at = vec2(dot(point, side), dot(point, up)) / reach.xy;
    }
    const vec2 uv = middle + clamp(at, vec2(-1.1), vec2(1.1)) * scale;
    const vec4 texel = textureGrad(material.diffuse, uv, dx, dy);
    color += texel * vWeights[i];
    normals += (textureGrad(material.normal, uv, dx, dy).rgb * 2.0 - texel.a) * vWeights[i];
    emitted += textureGrad(material.emissionMap, uv, dx, dy).rgb * vWeights[i];
    distances += travel * texel.a * vWeights[i];
  }

  const Instance instance = draw.instances.at[vInstance];
  const float covered = max(color.a, 1e-3);
  Look look;
  look.at = (instance.model * vec4(box.center + vEye + ray * (distances / covered), 1.0)).xyz;
  look.flatNormal = normalize(instance.normal * (length(normals) > 1e-4 ? normals : vec3(0.0, 1.0, 0.0)));
  look.normal = look.flatNormal;
  look.uv = vec2(0.0);
  look.color = color.rgb / covered;
  look.alpha = color.a;
  look.metallic = material.metallic;
  look.roughness = material.roughness;
  look.occlusion = material.occlusionStrength;
  look.refraction = 0.0;
  look.emission = emitted / covered * material.emission;
  return look;
}
