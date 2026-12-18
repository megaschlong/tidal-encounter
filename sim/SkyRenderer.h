// SPDX-License-Identifier: MIT
#pragma once
#include <QRectF>
#include "SimEngine.h"

class QSGNode;
class QQuickWindow;

// Fast sky background:
//   - Bakes the smooth 3D procedural haze (fbm3) once into a tiny 512x256 R8
//     texture (128 KiB), eliminating 32 3D-noise hashes per 4K pixel per frame.
//   - Draws the sky background + early-rejected far galaxies in one fullscreen
//     opaque quad (shaders/skybg.frag).
//   - Draws the 4 spherical background star layers as GPU vertex-pull 1-pixel
//     points from a static index buffer (shaders/skystar.vert), falling back to
//     the fragment shader only when looking directly near a world pole.
namespace sky {

struct Params {
    CameraPose cam;
    QRectF canvas;
    float width = 0.f;
    float height = 0.f;
    float brightness = 1.f;
    float starCount = 1.f;  // background star count multiplier (0.25-2)
};

QSGNode* update(QSGNode* oldNode, QQuickWindow* window, const Params& p);

} // namespace sky
