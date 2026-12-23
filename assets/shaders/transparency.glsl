// What transparent surfaces see of the opaque picture behind them: reflections (see ssr.h) and refraction

#include "depth.glsl"
#include "screenRay.glsl"

float depthBehind(vec2 uv) { return textureLod(sampler2DOf(frame.opaqueDepth), uv, 0.0).r; }

vec3 colorBehind(vec2 uv) {
  const vec3 color = clamp(textureLod(sampler2DOf(frame.opaqueColor), uv, 0.0).rgb, vec3(0.0), vec3(64.0));
  return any(isnan(color)) ? vec3(0.0) : color;
}

// rgb what the surface reflects of the screen, a how sure that is
vec4 traceReflection(vec3 at, vec3 normal, float roughness) {
  if (frame.reflectionIntensity <= 0.0 || roughness >= frame.reflectionRoughest)
    return vec4(0.0);
  const float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
  const ScreenRay ray = ScreenRay(frame.opaqueDepth, frame.projection, frame.near, frame.reflectionReach,
                                  frame.reflectionThickness, 16, jitter);
  const ScreenHit hit = marchScreen(ray, (frame.view * vec4(at, 1.0)).xyz, normalize(mat3(frame.view) * normal));
  if (!hit.found)
    return vec4(0.0);
  const float sure = reflectionSureness(hit, hit.place, frame.reflectionReach, roughness, frame.reflectionRoughest);
  return vec4(colorBehind(hit.place), clamp(sure * frame.reflectionIntensity, 0.0, 1.0));
}

// What is behind the surface, moved by how it bends the light: more the farther behind it is
vec3 refracted(vec3 normal, float strength) {
  const vec2 here = gl_FragCoord.xy * frame.pixel;
  const float behind = depthBehind(here);
  const vec2 info = vec2(frame.projection[2][2], frame.projection[3][2]);
  const float gap = behind < 1.0 ? max(viewDepth(info, behind) - 1.0 / gl_FragCoord.w, 0.0) : 4.0;
  const vec2 bend = (mat3(frame.view) * normal).xy * (strength * 0.12 * clamp(gap * 0.25, 0.08, 1.0));
  const vec2 there = clamp(here + bend, vec2(0.001), vec2(0.999));
  return colorBehind(depthBehind(there) < gl_FragCoord.z ? here : there); // not what is in front of the surface
}
