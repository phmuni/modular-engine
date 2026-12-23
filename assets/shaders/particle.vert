#version 460
// A particle is a square that faces the camera, two triangles. Drawn after tone mapping, where the fog's color is not
// theirs to mix toward, so they fade out into the fogged scene behind them instead.
//
// With a point-mass gravitational lens (see GravityLens) they are drawn twice: instance 0 is the primary image,
// instance 1 the secondary one on the opposite side of the lens.

#include "textures.glsl"
#include "frame.glsl"

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vCorner; // from -1 to 1

struct Particle {
  vec3 position;
  vec4 color;
  float size;
};
layout(buffer_reference, scalar) readonly buffer Particles { Particle at[]; };

layout(push_constant, scalar) uniform Push {
  Frame pass;
  Particles particles;
  float scale;      // the render scale: sizes are in pixels of a picture that is not scaled
  float lensRadius; // Schwarzschild radius, 0: no lens
  vec3 lensPosition;
  float lensMaxMagnification;
} push;
#define frame push.pass.data

const float LARGEST = 511.0; // in pixels

void main() {
  const Particle particle = push.particles.at[gl_VertexIndex / 6];
  const int corner = gl_VertexIndex % 6; // 0 1 2, 2 1 3
  const int which = corner < 3 ? corner : corner == 3 ? 2 : corner == 4 ? 1 : 3;
  vCorner = vec2(which & 1, which >> 1) * 2.0 - 1.0;
  vColor = vec4(0.0);
  gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // nowhere

  vec4 seen = frame.view * vec4(particle.position, 1.0);
  float magnification = 1.0;
  if (push.lensRadius > 0.0) {
    const vec3 lens = (frame.view * vec4(push.lensPosition, 1.0)).xyz;
    const float lensDepth = -lens.z, depth = -seen.z;
    if (lensDepth > 0.0 && depth > lensDepth) {
      // Where it is on the lens plane, from the lens
      const vec2 beta = seen.xy * (lensDepth / depth) - lens.xy;
      const float b = max(length(beta), 1e-4);

      // Thin-lens Einstein radius on the lens plane: grows with the distance behind the lens
      const float einstein2 = 2.0 * push.lensRadius * (depth - lensDepth) * lensDepth / depth;
      const float root = sqrt(b * b + 4.0 * einstein2), side = gl_InstanceIndex == 0 ? 1.0 : -1.0;
      const float u = b / max(sqrt(einstein2), 1e-4);
      magnification = min((u * u + 2.0) / (2.0 * u * sqrt(u * u + 4.0)) + 0.5 * side, push.lensMaxMagnification);

      // Back from the lens plane to the particle's own depth, so depth testing still works
      seen.xy = (lens.xy + beta / b * 0.5 * (b + root * side)) * (depth / lensDepth);
    } else if (gl_InstanceIndex != 0) {
      return; // not behind the lens: there is no secondary image
    }
  }
  if (seen.z >= 0.0)
    return; // behind the camera

  // Lensing keeps surface brightness: magnified images grow, demagnified ones fade
  const float fade = throughFog(frame.fog, length(seen.xyz)) * throughAir(frame.air, frame.eye, particle.position);
  vColor = vec4(particle.color.rgb, particle.color.a * min(magnification, 1.0) * fade);
  const float size =
      clamp(particle.size * sqrt(max(magnification, 1.0)) * (300.0 / -seen.z) * push.scale, 1.0, LARGEST);
  gl_Position = frame.projection * seen;
  gl_Position.xy += vCorner * size * frame.pixel * gl_Position.w;
}
