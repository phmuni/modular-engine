#version 460
// GRADIENT: a decorator's gradient instead of a picture

#include "ui.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) in noperspective vec2 vPlace;
layout(location = 0) out vec4 outColor;

#ifdef GRADIENT
vec4 look() {
  const UiGradient gradient = push.gradient.data;
  const vec2 away = vUv - gradient.from;
  float t;
  if (gradient.kind == 0) {
    t = dot(gradient.along, away) / dot(gradient.along, gradient.along);
  } else if (gradient.kind == 1) {
    t = length(gradient.along * away);
  } else {
    const vec2 turned = vec2(gradient.along.x * away.x + gradient.along.y * away.y,
                             gradient.along.x * away.y - gradient.along.y * away.x);
    t = 0.5 + atan(-turned.x, turned.y) / (2.0 * 3.14159265);
  }
  if (gradient.repeats != 0) {
    const float first = gradient.positions[0];
    t = first + mod(t - first, gradient.positions[gradient.stops - 1] - first);
  }
  vec4 color = gradient.colors[0];
  for (int i = 1; i < gradient.stops; ++i)
    color = mix(color, gradient.colors[i], smoothstep(gradient.positions[i - 1], gradient.positions[i], t));
  return color;
}
#else
vec4 look() { return texture(sampler2DOf(push.picture), vUv); }
#endif

void main() { outColor = vColor * look() * texture(sampler2DOf(push.clip), vPlace).r; }
