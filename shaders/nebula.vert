#version 440
// SPDX-License-Identifier: MIT
// Window nebulae: see sim/WindowNebula.h
layout(location=0) in vec2 pos;    // item pixels
layout(location=1) in vec2 local;  // pixels from the window's top-left corner
layout(location=2) in vec4 win;    // width, active, seed, groups (1 left, 2 right, 3 both)
layout(location=3) in vec4 reach;  // side reach left/right (px), top reach left/right (fraction)

layout(location=0) out vec2 vLocal;
layout(location=1) out vec4 vWin;
layout(location=2) out vec4 vReach;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float glow;
    float dust;
    float swell;
    vec4 driftA;
    vec4 driftB;
};

void main() {
    vLocal = local;
    vWin = win;
    vReach = reach;
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
