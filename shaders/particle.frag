#version 440
// SPDX-License-Identifier: MIT
layout(location=0) in vec2 vUV;
layout(location=1) in vec4 vColor;
layout(location=2) in vec2 vParams;

layout(location=0) out vec4 fragColor;

void main() {
    float r2 = dot(vUV, vUV);
    if (r2 >= 1.0) discard;
    float sharp = vParams.x;
    float absorb = vParams.y;
    float halo = exp(-3.0 * r2);
    float kernel = halo;
    if (sharp > 4.2) {
        float core = exp(-sharp * r2);
        kernel = mix(halo, 0.85 * core + 0.15 * halo, smoothstep(4.2, 8.5, sharp));
    }
    float mask = kernel * (1.0 - smoothstep(0.68, 1.0, r2));
    float a = clamp(mask * vColor.a, 0.0, 1.0);
    // Premultiplied alpha blending (ONE, ONE_MINUS_SRC_ALPHA):
    //   absorb = 0.0 -> pure additive light emission (rgb*a, 0)
    //   absorb > 0.0 -> translucent / absorbing dark dust cloud (rgb*a, a*absorb)
    fragColor = vec4(vColor.rgb * a, a * absorb);
}
