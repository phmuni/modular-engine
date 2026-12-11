#version 330 core
// Ground-truth ambient occlusion (GTAO): the other way Ssao computes the AO, from the same depth prepass. Around each
// visible point it looks along a few directions on the screen for how high the geometry rises on either side (the
// horizons), and integrates how much of the sky is left between them, weighted by the surface's normal. It is closer to
// the real thing than counting samples: no dark halos, and creases darken evenly.

in vec2 TexCoords;
layout(location = 0) out float FragColor;
layout(location = 1) out float ViewDepth; // view-space z, for the blur

uniform sampler2D depthTexture;
uniform vec4 projInfo;  // see ssao.frag
uniform int depthScale; // this pass may be smaller than the depth texture, by this factor
uniform float radius;
uniform float intensity;
uniform int slices; // directions looked along
uniform int steps;  // looks to each side of each
uniform int frame;  // turns the pattern each frame while the image is gathered over several (TAA)

const float PI = 3.14159265;
const float MAX_PIXELS = 256.0; // how far on the screen it looks, whatever the radius: near the camera it would be all of it

float viewZ(float depth) { return -projInfo.w / (depth * 2.0 - 1.0 + projInfo.z); }

vec3 viewPosAt(ivec2 pixel, ivec2 depthSize) {
    pixel = clamp(pixel, ivec2(0), depthSize - 1);
    float z = viewZ(texelFetch(depthTexture, pixel, 0).r);
    vec2 ndc = (vec2(pixel) + 0.5) / vec2(depthSize) * 2.0 - 1.0;
    return vec3(ndc * projInfo.xy * -z, z);
}

// How high (the cosine from the view direction) the geometry at `pixel` rises above the point, if that is above `horizon`
float risen(float horizon, float low, ivec2 pixel, ivec2 depthSize, vec3 position, vec3 viewDir) {
    if (pixel.x < 0 || pixel.y < 0 || pixel.x >= depthSize.x || pixel.y >= depthSize.y)
        return horizon;
    vec3 delta = viewPosAt(pixel, depthSize) - position;
    float distance = length(delta);
    if (distance < 1e-5)
        return horizon;
    // What is farther than the radius stops counting, over its last part
    float counts = clamp((radius - distance) / (radius * 0.6), 0.0, 1.0);
    return max(horizon, mix(low, dot(delta, viewDir) / distance, counts));
}

float arc(float horizon, float n, float cosN, float sinN) {
    return 0.25 * (cosN + 2.0 * horizon * sinN - cos(2.0 * horizon - n));
}

void main() {
    ivec2 depthSize = textureSize(depthTexture, 0);
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * depthScale, depthSize - 1);
    float depth = texelFetch(depthTexture, pixel, 0).r;
    ViewDepth = viewZ(depth);
    FragColor = 1.0;
    if (depth >= 1.0) // the sky
        return;

    vec3 position = viewPosAt(pixel, depthSize);
    // The normal, as ssao.frag rebuilds it
    vec3 left = viewPosAt(pixel + ivec2(-1, 0), depthSize), right = viewPosAt(pixel + ivec2(1, 0), depthSize);
    vec3 down = viewPosAt(pixel + ivec2(0, -1), depthSize), up = viewPosAt(pixel + ivec2(0, 1), depthSize);
    bool useRight = abs(right.z - position.z) < abs(position.z - left.z);
    bool useUp = abs(up.z - position.z) < abs(position.z - down.z);
    if (pixel.x == 0) useRight = true;
    if (pixel.x >= depthSize.x - 1) useRight = false;
    if (pixel.y == 0) useUp = true;
    if (pixel.y >= depthSize.y - 1) useUp = false;
    vec3 dx = useRight ? right - position : position - left;
    vec3 dy = useUp ? up - position : position - down;
    vec3 normal = normalize(cross(dx, dy));
    vec3 viewDir = normalize(-position);

    // The radius on the screen; too small to look around in, there is nothing to find
    float reach = radius / (projInfo.y * -position.z) * 0.5 * float(depthSize.y);
    if (reach < 1.5)
        return;
    reach = min(reach, MAX_PIXELS);
    // Off the surface a little, as the depth is coarse
    position += normal * (0.002 * -position.z);

    // A 4x4 pattern the blur averages out: which way the directions are turned, and how far along the first look is
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    float turn = (float(((cell.x + cell.y) & 3) * 4 + (cell.x & 3)) + 0.5) / 16.0;
    float along = (float((cell.y - cell.x) & 3) + 0.5) / 4.0;
    turn = fract(turn + float(frame) * 0.61803399);
    along = fract(along + float(frame) * 0.75487767);

    float visible = 0.0;
    for (int s = 0; s < slices; ++s) {
        float angle = (float(s) + turn) * PI / float(slices);
        vec2 direction = vec2(cos(angle), sin(angle));

        // The plane the direction and the view make, and the normal in it
        vec3 side = vec3(direction, 0.0);
        vec3 across = side - dot(side, viewDir) * viewDir;
        vec3 axis = normalize(cross(side, viewDir));
        vec3 flatNormal = normal - axis * dot(normal, axis);
        float flatLength = length(flatNormal);
        if (flatLength < 1e-4) {
            visible += 1.0;
            continue;
        }
        float cosN = clamp(dot(flatNormal, viewDir) / flatLength, -1.0, 1.0);
        float n = sign(dot(across, flatNormal)) * acos(cosN);
        float sinN = sin(n);

        // The lowest the horizons can be is the surface itself
        float low0 = cos(n + PI * 0.5), low1 = cos(n - PI * 0.5);
        float horizon0 = low0, horizon1 = low1;
        for (int i = 0; i < steps; ++i) {
            float t = (float(i) + along) / float(steps);
            vec2 offset = direction * max(t * t * reach, float(depthScale) + float(i));
            horizon0 = risen(horizon0, low0, pixel + ivec2(round(offset)), depthSize, position, viewDir);
            horizon1 = risen(horizon1, low1, pixel - ivec2(round(offset)), depthSize, position, viewDir);
        }
        float h0 = -acos(clamp(horizon1, -1.0, 1.0)), h1 = acos(clamp(horizon0, -1.0, 1.0));
        visible += flatLength * (arc(h0, n, cosN, sinN) + arc(h1, n, cosN, sinN));
    }
    FragColor = pow(clamp(visible / float(slices), 0.0, 1.0), intensity);
}
