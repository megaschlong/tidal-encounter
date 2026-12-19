#version 440
// SPDX-License-Identifier: MIT
layout(location=0) in vec2 pos;
layout(location=1) in vec2 uv;
layout(location=0) out vec2 vUV;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float brightness;
    float focal;
    float starCount;
    vec4 resAndFlags; // xy = resolution, z = portrait (0/1), w = drawStarsInFrag (0/1, pole fallback)
    vec4 canvas;      // full picture in item pixels (x, y, w, h)
    mat4 camBasis;    // columns: screen right, screen down, back (toward eye)
};

void main() {
    vUV = uv;
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
