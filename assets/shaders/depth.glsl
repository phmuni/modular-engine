// Where what the depth buffer has is, seen from the camera

// How far in front of the camera a depth is; `info`: projection[2][2] and [3][2]
float viewDepth(vec2 info, float depth) { return info.y / min(depth + info.x, -1e-7); }

// The place in the camera's space; `info` is of the projection: 1 / [0][0], 1 / [1][1], [2][2] and [3][2]
vec3 viewPosition(vec4 info, vec2 uv, float depth) {
  const float away = viewDepth(info.zw, depth);
  return vec3((uv * 2.0 - 1.0) * info.xy * away, -away);
}
