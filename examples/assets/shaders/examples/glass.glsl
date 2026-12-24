// Glass: clear, glossy pane with slight refraction and cool tint. Reflects what is on screen when SSR is on.
#pragma blend
#pragma refracts // even with glassRefraction at 0 it shows the opaque scene behind it, not other glass or water
#pragma noshadow

struct Params {
    vec3 glassTint;
    float glassAlpha;
    float glassRoughness;
    float glassRefraction;
};
const Params defaults = Params(vec3(0.88, 0.94, 0.98), 0.14, 0.04, 0.18);

void surface(inout Surface s) {
    float facing = max(dot(normalize(s.normal), s.viewDir), 0.0);
    float fresnel = pow(1.0 - facing, 4.0);
    s.albedo = params.glassTint;
    s.alpha = clamp(params.glassAlpha + fresnel * 0.35, 0.0, 1.0);
    s.roughness = params.glassRoughness;
    s.metallic = 0.0;
    s.refraction = params.glassRefraction;
}
