#version 330 core
// How far across the picture this point moved since the last frame, as a share of it (see motion.vert)

in vec4 Now;
in vec4 Before;
out vec2 Motion;

uniform sampler2D depthTexture; // the scene as it was drawn
uniform vec4 projInfo;          // see ssao.frag

float viewZ(float depth) { return -projInfo.w / (depth * 2.0 - 1.0 + projInfo.z); }

void main() {
    // Only what is seen: what is behind something, or cut out of the model, is not what is in the picture
    float mine = viewZ(gl_FragCoord.z);
    float seen = viewZ(texelFetch(depthTexture, ivec2(gl_FragCoord.xy), 0).r);
    float tolerance = 2.0 * fwidth(mine) + 0.002 * abs(mine) + 0.001;
    if (abs(mine - seen) > tolerance || Before.w < 0.01) // nor what was behind the camera
        discard;
    Motion = (Now.xy / Now.w - Before.xy / Before.w) * 0.5;
}
