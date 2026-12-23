// Reflections found on the screen: a ray is marched through the depth of the opaque scene

struct ScreenHit {
  bool found;
  vec2 place;   // on the screen
  vec3 at;      // in the camera's space
  float travel; // from the ray's start
  float facing; // 1, down to 0 for a ray that comes back to the camera, which sees nothing of what it meets
};

struct ScreenRay {
  Texture depth;
  mat4 projection;
  float near;
  float reach;
  float thickness; // how far behind a surface the ray may be and still have met it
  int steps;
  float jitter; // where in its step it looks, 0 to 1
};

ScreenHit marchScreen(ScreenRay ray, vec3 origin, vec3 normal) {
  ScreenHit hit = ScreenHit(false, vec2(0.0), vec3(0.0), 0.0, 0.0);
  const vec3 r = normalize(reflect(normalize(origin), normal));
  hit.facing = clamp(1.0 - max(r.z, 0.0) * 2.0, 0.0, 1.0);
  // Off the surface a little, not to meet it on the first step
  const vec3 start = origin + normal * (0.02 + 0.002 * abs(origin.z));
  const float far = r.z > 1e-5 ? min(ray.reach, max((-ray.near - start.z) / r.z, 0.0)) : ray.reach;
  if (hit.facing <= 0.0 || far <= 1e-3)
    return hit;

  // On the screen, where the depth and 1 / w are straight along the ray: nothing is divided while marching
  const vec3 end = start + r * far;
  const vec4 clip0 = ray.projection * vec4(start, 1.0), clip1 = ray.projection * vec4(end, 1.0);
  const float k0 = 1.0 / max(clip0.w, 1e-5), k1 = 1.0 / max(clip1.w, 1e-5);
  const vec3 p0 = vec3(clip0.xy * k0 * 0.5 + 0.5, clip0.z * k0);
  const vec3 along = vec3(clip1.xy * k1 * 0.5 + 0.5, clip1.z * k1) - p0;
  float last = 1.0; // where it leaves the screen
  if (abs(along.x) > 1e-6)
    last = min(last, ((along.x > 0.0 ? 1.0 : 0.0) - p0.x) / along.x);
  if (abs(along.y) > 1e-6)
    last = min(last, ((along.y > 0.0 ? 1.0 : 0.0) - p0.y) / along.y);
  if (last <= 1e-5)
    return hit;

#define DEPTH_AT(uv) textureLod(sampler2DOf(ray.depth), uv, 0.0).r
  const vec2 info = vec2(ray.projection[2][2], ray.projection[3][2]);
  const float part = last / float(max(ray.steps, 1));
  float before = 0.0, now = part * (0.25 + 0.75 * ray.jitter);
  bool wasBehind = false;
  for (int i = 0; i < ray.steps && now <= last; ++i) {
    const vec3 p = p0 + along * now;
    const float stored = DEPTH_AT(p.xy);
    const bool behind = stored < 1.0 && p.z > stored;
    if (behind && !wasBehind) {
      // It went behind something in this step: where, halving five times
      float low = before, high = now;
      for (int k = 0; k < 5; ++k) {
        const float middle = 0.5 * (low + high), there = DEPTH_AT(p0.xy + along.xy * middle);
        if (there < 1.0 && p0.z + along.z * middle > there)
          high = middle;
        else
          low = middle;
      }
      const vec3 found = p0 + along * high;
      const float there = DEPTH_AT(found.xy);
      const float past = viewDepth(info, found.z) - viewDepth(info, there);
      if (there < 1.0 && past >= -0.02 && past < ray.thickness) {
        hit.found = true;
        hit.place = found.xy;
        hit.at = mix(start * k0, end * k1, high) / max(mix(k0, k1, high), 1e-6);
        hit.travel = length(hit.at - start);
        return hit;
      }
    }
    wasBehind = behind;
    before = now;
    now += part;
  }
#undef DEPTH_AT
  return hit;
}

// How sure a reflection is, from 0 to 1: less toward the screen's edges, far along the ray and for rough surfaces.
// `place`: where on the screen its color was read
float reflectionSureness(ScreenHit hit, vec2 place, float reach, float roughness, float roughest) {
  const vec2 edge = min(place, 1.0 - place);
  return smoothstep(0.0, 0.1, min(edge.x, edge.y)) * hit.facing * (1.0 - smoothstep(reach * 0.75, reach, hit.travel)) *
         (1.0 - smoothstep(roughest * 0.6, roughest, roughness));
}
