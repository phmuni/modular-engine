#version 330 core
// Infinite horizontal XZ plane (y = 0) editor grid with highlighted X (red) and Z (blue) axes

in vec3 nearPoint;
in vec3 farPoint;

uniform mat4 viewProjection;
uniform vec3 cameraPos;
uniform int gammaCorrect;

out vec4 FragColor;

float gridLine(vec2 coord, float scale, float width) {
    vec2 p = coord / scale;
    vec2 deriv = max(fwidth(p), vec2(1e-5));
    vec2 grid = abs(fract(p - 0.5) - 0.5) / deriv;
    float d = min(grid.x, grid.y);
    return 1.0 - smoothstep(width - 0.5, width + 0.5, d);
}

void main() {
    vec3 ray = farPoint - nearPoint;
    if (abs(ray.y) < 1e-6)
        discard;

    float t = -nearPoint.y / ray.y;
    if (t < 0.0)
        discard;

    vec3 worldPos = nearPoint + t * ray;

    vec4 clipPos = viewProjection * vec4(worldPos, 1.0);
    float ndcDepth = clipPos.z / clipPos.w;
    if (ndcDepth < -1.0 || ndcDepth > 1.0)
        discard;
    gl_FragDepth = ndcDepth * 0.5 + 0.5;

    // Anti-aliased minor (1m) and major (10m) grid lines
    float minorLine = gridLine(worldPos.xz, 1.0, 0.85);
    float majorLine = gridLine(worldPos.xz, 10.0, 1.15);

    // Thicker X (z = 0, red) and Z (x = 0, blue) origin axes
    vec2 axisDeriv = max(fwidth(worldPos.xz), vec2(1e-5));
    float axisWidth = 1.8;
    float xAxis = 1.0 - smoothstep(axisWidth - 0.5, axisWidth + 0.5, abs(worldPos.z) / axisDeriv.y);
    float zAxis = 1.0 - smoothstep(axisWidth - 0.5, axisWidth + 0.5, abs(worldPos.x) / axisDeriv.x);

    // Distance fade scaled gently by camera height so the grid remains readable from high vantage points
    float fadeRadius = max(abs(cameraPos.y) * 5.0, 60.0);
    float dist = length(worldPos.xz - cameraPos.xz);
    float distFade = 1.0 - smoothstep(fadeRadius * 0.25, fadeRadius, dist);

    // Grazing-angle fade to prevent horizon shimmer
    vec3 rayDir = normalize(ray);
    float angleFade = smoothstep(0.015, 0.12, abs(rayDir.y));
    float fade = distFade * angleFade;

    // Fade minor 1m lines sooner when zoomed far out
    float minorFade = 1.0 - smoothstep(fadeRadius * 0.15, fadeRadius * 0.55, dist);

    vec3 color = vec3(0.45, 0.45, 0.48);
    float alpha = minorLine * 0.26 * minorFade;

    if (majorLine > 0.0) {
        color = mix(color, vec3(0.62, 0.62, 0.66), majorLine);
        alpha = max(alpha, majorLine * 0.45);
    }

    // X axis (z = 0): red; Z axis (x = 0): blue
    if (xAxis > 0.0 || zAxis > 0.0) {
        vec3 xCol = vec3(0.88, 0.28, 0.28);
        vec3 zCol = vec3(0.28, 0.54, 0.94);
        if (xAxis >= zAxis) {
            color = mix(color, xCol, xAxis);
            alpha = max(alpha, xAxis * 0.85);
        } else {
            color = mix(color, zCol, zAxis);
            alpha = max(alpha, zAxis * 0.85);
        }
    }

    alpha *= fade;
    if (alpha < 0.004)
        discard;

    if (gammaCorrect != 0)
        color = pow(color, vec3(2.2));

    FragColor = vec4(color, alpha);
}
