#version 440
// SPDX-License-Identifier: MIT
layout(location=0) in vec2 pos;
layout(location=1) in vec2 uv;
layout(location=2) in vec4 color;
layout(location=3) in vec2 params; // x = sharpness, y = absorb (0 = additive, 1 = premult alpha)

layout(location=0) out vec2 vUV;
layout(location=1) out vec4 vColor;
layout(location=2) out vec2 vParams;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};

void main() {
    vUV = uv;
    vColor = vec4(color.rgb, color.a * qt_Opacity);
    vParams = params;
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
