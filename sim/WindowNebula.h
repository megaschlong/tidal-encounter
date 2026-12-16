// SPDX-License-Identifier: MIT
#pragma once
#include <QRectF>
#include <QVariantList>
#include <vector>

class QSGGeometryNode;
class QQuickWindow;

// "Window nebulae": the wallpaper draws glowing gas and dust around the top
// corners of the windows in front of it, where a window's button groups sit,
// so a see-through title bar (the Strömgren decoration) seems to sit in a cloud
// that belongs to the galaxies behind it.
//
// Each window gets a plume around its left button group (x..x+78) and one
// around its right group (right-150..right): Strömgren's default layout, a
// 6 px pad and buttons on a 36 px pitch. The gas uses the decoration's own
// light model and colours, so it picks up where the decoration's gas fades
// out at the top edge of its see-through bar. It is brightest beside the
// buttons and breaks up into wisps and grains as it thins, rising up to about
// 60 px above the top edge and wrapping round the free top corners and a
// little way down the sides; it is also drawn inside the top 36 px, under the
// title bar. Every edge of it reaches exactly zero and none is a straight
// line. Sides that face another window within about 12 px get no spill, so
// tiled seams stay a clean dark lane. The active window's gas is lit; the
// others show only faint unlit dust.
//
// Drawing: a handful of small quads per window (never the whole screen), with
// a shader that shapes a soft power-law falloff around each button by a
// domain-warped noise field. The noise is baked once into a small tileable,
// mipmapped texture; a pixel of gas costs ten texture reads (five for each
// corner's pattern, blended where the two meet on a short bar). With no
// windows there is no node and no cost.
namespace nebula {

constexpr int kMaxWindows = 16;

struct Window {
    QRectF rect;          // frame geometry (decoration included), in item pixels
    bool active = false;
    float seed = 0.f;     // 0..1, keeps each window's gas pattern its own
    double stack = 0.0;   // stacking order, higher is in front
};

// Parse what QML hands over: a list of maps with x, y, width, height, active,
// stack and id (any string or number that identifies the window).
std::vector<Window> parse(const QVariantList& list);

// Values that change every frame.
struct Frame {
    double time = 0.0;  // the simulation's animation clock (stops when paused or at speed 0)
    float glow = 1.f;   // emission strength (setting x brightness x sound)
    float dust = 1.f;   // dust opacity scale
    float swell = 0.f;  // extra reach from the sound, as a fraction
};

// Build or refresh the node for these windows on an item of size w x h. Returns
// null when there is nothing to draw (the old node, if any, is deleted).
// 'geometryChanged' says whether the windows or the item size moved since the
// last call; otherwise only the per-frame values are updated.
QSGGeometryNode* update(QSGGeometryNode* node, QQuickWindow* window, const std::vector<Window>& windows,
                        float w, float h, bool geometryChanged, const Frame& frame);

} // namespace nebula
