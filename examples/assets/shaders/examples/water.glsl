// Water: waves that move the surface (vertex), a see-through tint that turns bright and opaque at glancing angles
// (surface). Put it on a flat, finely divided plane: the vertices need to be there to move.
#pragma blend
#pragma refracts
#pragma noshadow // see-through water casts no shadow; without this line the waves would show in it

struct Params {
    vec3 shallowColor;
    vec3 deepColor;
    float waveHeight;
    float waveSpeed;
    float waveScale;
    float waterAlpha;
};
const Params defaults = Params(vec3(0.25, 0.75, 0.85), vec3(0.04, 0.3, 0.5), 0.12, 1.0, 1.5, 0.7);

float waveAt(vec2 p) {
    return sin(p.x * params.waveScale + time * params.waveSpeed) * 0.5 +
           sin(p.y * params.waveScale * 1.3 - time * params.waveSpeed * 0.8) * 0.5;
}

void vertex(inout VertexData v) {
    const float e = 0.05;
    vec2 p = v.position.xz;
    float h = waveAt(p);
    float hx = waveAt(p + vec2(e, 0.0));
    float hz = waveAt(p + vec2(0.0, e));
    v.position.y += h * params.waveHeight;
    v.normal = normalize(vec3(-(hx - h) * params.waveHeight / e, 1.0, -(hz - h) * params.waveHeight / e));
}

void surface(inout Surface s) {
    float facing = max(dot(normalize(s.normal), s.viewDir), 0.0);
    float edge = pow(1.0 - facing, 3.0);
    s.albedo = mix(params.deepColor, params.shallowColor, edge);
    s.emission = params.shallowColor * edge * 0.25;
    s.alpha = mix(params.waterAlpha * 0.45, 0.9, edge);
    s.roughness = 0.08;                // smooth: sharp highlights and reflections
    s.refraction = 0.3;                // bends what is beneath the surface
}
