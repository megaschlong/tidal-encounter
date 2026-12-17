#version 440
// SPDX-License-Identifier: MIT
layout(location=0) in vec4 vColor;

layout(location=0) out vec4 fragColor;

void main() {
    fragColor = vColor; // premultiplied, alpha 0: pure additive light
}
