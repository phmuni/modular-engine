#version 330 core
// Temporal antialiasing (see taa.h): this frame's picture, drawn shifted by a part of a pixel, blended into the picture
// gathered over the frames before it, which is first moved to where each thing is now and kept to what is around it now.

in vec2 TexCoords;
out vec4 FragColor;

uniform sampler2D sceneTexture;
uniform sampler2D depthTexture;
uniform sampler2D motionTexture;  // what moved on its own (motion.frag); past 100 where nothing did
uniform sampler2D historyTexture; // the picture so far
uniform int hasHistory;
uniform mat4 reproject; // from this frame's picture (its shift included) to the last one's
uniform vec2 shift;     // this frame's, in pixels

// Colors squeezed below 1 and apart into brightness and tint: a bright speck does not outweigh what is around it
vec3 pack(vec3 c) {
    c = max(c, vec3(0.0));
    c /= 1.0 + dot(c, vec3(0.25, 0.5, 0.25));
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 unpack(vec3 c) {
    vec3 rgb = vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
    return max(rgb, vec3(0.0)) / max(1.0 - c.x, 1e-3);
}

// The picture so far between its pixels, sharply (Catmull-Rom in 5 reads): read blurred, it would blur more each frame
vec3 historyAt(vec2 uv) {
    vec2 size = vec2(textureSize(historyTexture, 0));
    vec2 position = uv * size;
    vec2 center = floor(position - 0.5) + 0.5;
    vec2 f = position - center;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 at0 = (center - 1.0) / size, at3 = (center + 2.0) / size, at12 = (center + w2 / w12) / size;
    vec3 sum = textureLod(historyTexture, vec2(at12.x, at0.y), 0.0).rgb * (w12.x * w0.y) +
               textureLod(historyTexture, vec2(at0.x, at12.y), 0.0).rgb * (w0.x * w12.y) +
               textureLod(historyTexture, at12, 0.0).rgb * (w12.x * w12.y) +
               textureLod(historyTexture, vec2(at3.x, at12.y), 0.0).rgb * (w3.x * w12.y) +
               textureLod(historyTexture, vec2(at12.x, at3.y), 0.0).rgb * (w12.x * w3.y);
    float weights = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weights, vec3(0.0));
}

void main() {
    ivec2 size = textureSize(sceneTexture, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);

    // What is here now, and how varied it is around
    vec3 sum = vec3(0.0), squares = vec3(0.0), current = vec3(0.0);
    float weights = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec3 color = pack(texelFetch(sceneTexture, clamp(pixel + ivec2(x, y), ivec2(0), size - 1), 0).rgb);
            sum += color;
            squares += color * color;
            vec2 away = vec2(x, y) - shift; // where this one really was drawn
            float weight = exp(-2.29 * dot(away, away));
            current += color * weight;
            weights += weight;
        }
    }
    current /= weights;
    if (hasHistory == 0) {
        FragColor = vec4(unpack(current), 1.0);
        return;
    }

    // How it moved: the nearest thing around decides, so that an edge moves with what it is the edge of
    ivec2 nearest = pixel;
    float depth = texelFetch(depthTexture, pixel, 0).r;
    for (int i = 0; i < 4; ++i) {
        ivec2 at = clamp(pixel + ivec2((i & 1) * 2 - 1, (i & 2) - 1), ivec2(0), size - 1);
        float other = texelFetch(depthTexture, at, 0).r;
        if (other < depth) {
            depth = other;
            nearest = at;
        }
    }
    vec2 motion = texelFetch(motionTexture, nearest, 0).rg;
    if (abs(motion.x) > 100.0) { // only the camera's
        vec2 uv = (vec2(nearest) + 0.5) / vec2(size);
        vec4 before = reproject * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
        motion = (uv - shift / vec2(size)) - (before.xy / before.w * 0.5 + 0.5);
    }
    vec2 from = TexCoords - motion;
    if (any(lessThan(from, vec2(0.0))) || any(greaterThan(from, vec2(1.0)))) { // it was out of the picture
        FragColor = vec4(unpack(current), 1.0);
        return;
    }

    // The picture so far, no further from what is here than what is around here: what is no longer there goes away
    vec3 mean = sum / 9.0;
    vec3 reach = sqrt(max(squares / 9.0 - mean * mean, vec3(0.0))) * 1.25;
    vec3 history = historyAt(from);
    // What is not a number once would stay in the picture for good
    history = any(isnan(history)) || any(isinf(history)) ? unpack(current) : history;
    history = pack(history);
    vec3 off = (history - mean) / max(reach, vec3(1e-4));
    float farthest = max(abs(off.x), max(abs(off.y), abs(off.z)));
    if (farthest > 1.0)
        history = mean + (history - mean) / farthest;
    FragColor = vec4(unpack(mix(history, current, 0.1)), 1.0);
}
