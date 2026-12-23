#version 460

#include "textures.glsl"
#include "frame.glsl"
#include "draw.glsl"
#define VARYING out
#include "impostor.glsl"

const float LAST = float(IMPOSTOR_VIEWS - 1);

// Impostors::viewDirection, and the picture's number
vec4 viewAt(vec2 cell) {
  cell = clamp(cell, vec2(0.0), vec2(LAST));
  const vec2 place = cell / LAST * 2.0 - 1.0, side = vec2(place.x + place.y, place.x - place.y) * 0.5;
  return vec4(normalize(vec3(side.x, 1.0 - abs(side.x) - abs(side.y), side.y)), cell.y * (LAST + 1.0) + cell.x);
}

void main() {
  const mat4 model = draw.instances.at[gl_InstanceIndex].model;
  vEye = (inverse(model) * vec4(frame.eye, 1.0)).xyz - box.center;
  vInstance = gl_InstanceIndex;

  // The three pictures around where the camera is on the map (from below, the ones from the horizon)
  const vec3 direction = normalize(vEye);
  vec3 upper = vec3(direction.x, max(direction.y, 0.0), direction.z);
  upper /= max(abs(upper.x) + upper.y + abs(upper.z), 1e-6);
  const vec2 place = (vec2(upper.x + upper.z, upper.x - upper.z) * 0.5 + 0.5) * LAST;
  const vec2 cell = min(floor(place), vec2(LAST - 1.0)), part = place - cell;
  vViews[0] = viewAt(cell);
  vViews[1] = viewAt(cell + (part.x > part.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0)));
  vViews[2] = viewAt(cell + 1.0);
  // A picture that hardly shows is left out, as reading one costs the same however little of it there is
  vWeights = max(vec3(1.0 - max(part.x, part.y), abs(part.x - part.y), min(part.x, part.y)) - 0.1, 0.0);
  vWeights /= vWeights.x + vWeights.y + vWeights.z;

  vec3 side = vec3(direction.z, 0.0, -direction.x); // the same axes as the pictures'
  side = length(side) > 1e-4 ? normalize(side) : vec3(1.0, 0.0, 0.0);
  const vec3 up = cross(direction, side);
  // A little larger than the box: the near half of it looks larger than its middle, where the quad is
  const vec2 corner = vec2((gl_VertexIndex & 1) * 2 - 1, (gl_VertexIndex & 2) - 1) * 1.1;
  const vec3 point = side * corner.x * dot(box.extent, abs(side)) + up * corner.y * dot(box.extent, abs(up));
  vRay = point - vEye;
  gl_Position = frame.viewProjection * model * vec4(box.center + point, 1.0);
}
