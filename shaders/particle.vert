#version 440
// SPDX-License-Identifier: MIT
layout(location=0) in vec2 pos;
layout(location=1) in vec2 uv;
layout(location=2) in vec4 colorAbsorb; // rgb (UNorm8), a = absorb (UNorm8)
layout(location=3) in vec2 alphaSharp;  // x = alpha, y = sharpness

layout(location=0) out vec2 vUV;
layout(location=1) out vec4 vColor;
layout(location=2) out vec2 vParams;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};

void main() {
    vUV = uv;
    vColor = vec4(colorAbsorb.rgb, alphaSharp.x * qt_Opacity);
    vParams = vec2(alphaSharp.y, colorAbsorb.a);
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
