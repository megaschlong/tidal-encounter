// SPDX-License-Identifier: MIT
#include "WindowNebula.h"
#include <QImage>
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGTexture>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace nebula {
namespace {

// Layout of a window's top edge, in logical pixels at scale 1. These match the
// constants at the top of shaders/nebula.frag.
constexpr float kBar   = 36.f;  // title bar height (the top of the frame geometry)
// The button groups are Strömgren's defaults: a 6 px pad, then buttons on a
// 36 px pitch (menu and on-all-desktops on the left; help, minimize,
// maximize and close on the right).
constexpr float kTop   = 64.f;  // furthest the gas reaches above the top edge
constexpr float kSide  = 40.f;  // furthest it reaches out from a free side (the visible gas ends well before)
constexpr float kDown  = 120.f; // how far down a free side it runs below the bar
constexpr float kLeft  = 78.f;  // left button group: x .. x + kLeft
constexpr float kRight = 150.f; // right button group: right - kRight .. right
constexpr float kTailL = 220.f; // the gas thins out along the bar over this distance from each group
constexpr float kTailR = 260.f;
constexpr float kSlack = 1.1f;  // quads leave room for the sound to stretch the reach (6 %)
constexpr float kSeam  = 12.f;  // a neighbour this close leaves no spill on that side

// Reach on a side facing a neighbour 'gap' pixels away: none within kSeam, and
// at most half of what is left, so a lane of plain wallpaper always remains.
float sideReach(float gap) { return std::clamp((gap - kSeam) * 0.5f, 0.f, kSide); }
float topFactor(float gap) { return std::clamp((gap - kSeam) / 72.f, 0.f, 1.f); }

bool overlaps(float a0, float a1, float b0, float b1) { return a0 < b1 && b0 < a1; }

struct Vertex {
    float x, y;            // item pixels
    float u, v;            // pixels from the window's top-left corner
    float w, active, seed, groups; // window width; 1 if active; pattern seed; 1 = left group, 2 = right, 3 = both
    float reachL, reachR, topL, topR; // side reach in px, top reach as a fraction, per plume
};

const QSGGeometry::AttributeSet& attributes() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),
        QSGGeometry::Attribute::create(1, 2, QSGGeometry::FloatType, false),
        QSGGeometry::Attribute::create(2, 4, QSGGeometry::FloatType, false),
        QSGGeometry::Attribute::create(3, 4, QSGGeometry::FloatType, false),
    };
    static QSGGeometry::AttributeSet set = { 4, sizeof(Vertex), attrs };
    return set;
}

// ---- noise texture -------------------------------------------------------
// Three independent channels of tileable gradient-noise fBm, 256 x 256, each
// stretched to fill 0..1. Alpha is opaque so nothing gets premultiplied away.
constexpr int kNoise = 256;

float fade(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

uint32_t hashCell(int x, int y, uint32_t seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// Perlin noise on a lattice of 'period' cells, wrapping, sampled at x, y in cells.
float gradientNoise(float x, float y, int period, uint32_t seed) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    const float xf = x - float(xi), yf = y - float(yi);
    auto grad = [&](int cx, int cy, float dx, float dy) {
        const uint32_t h = hashCell(((cx % period) + period) % period, ((cy % period) + period) % period, seed);
        const float a = float(h & 0xffffu) * (6.28318530718f / 65536.f);
        return std::cos(a) * dx + std::sin(a) * dy;
    };
    const float u = fade(xf), v = fade(yf);
    const float n00 = grad(xi, yi, xf, yf), n10 = grad(xi + 1, yi, xf - 1.f, yf);
    const float n01 = grad(xi, yi + 1, xf, yf - 1.f), n11 = grad(xi + 1, yi + 1, xf - 1.f, yf - 1.f);
    const float a = n00 + (n10 - n00) * u, b = n01 + (n11 - n01) * u;
    return a + (b - a) * v;
}

const QImage& noiseImage() {
    static QImage img;
    if (!img.isNull()) return img;
    std::vector<float> ch[3];
    for (int c = 0; c < 3; ++c) {
        ch[c].resize(kNoise * kNoise);
        const uint32_t seed = 101u + 977u * uint32_t(c);
        const int base = c == 2 ? 5 : 3; // the gas channel is a little finer than the two warp channels
        for (int y = 0; y < kNoise; ++y) {
            for (int x = 0; x < kNoise; ++x) {
                float v = 0.f, amp = 1.f;
                int period = base;
                for (int o = 0; o < 5; ++o) {
                    const float s = float(period) / float(kNoise);
                    v += amp * gradientNoise(float(x) * s, float(y) * s, period, seed + uint32_t(o) * 31u);
                    amp *= 0.5f;
                    period *= 2;
                }
                ch[c][y * kNoise + x] = v;
            }
        }
        // Stretch about +-2.2 standard deviations onto 0..1
        const auto& d = ch[c];
        const double mean = std::accumulate(d.begin(), d.end(), 0.0) / double(d.size());
        double var = 0.0;
        for (float v : d) var += (v - mean) * (v - mean);
        const float sd = float(std::sqrt(var / double(d.size())));
        for (float& v : ch[c]) v = std::clamp(0.5f + (v - float(mean)) / (4.4f * sd), 0.f, 1.f);
    }
    img = QImage(kNoise, kNoise, QImage::Format_RGBA8888);
    for (int y = 0; y < kNoise; ++y) {
        uchar* line = img.scanLine(y);
        for (int x = 0; x < kNoise; ++x) {
            for (int c = 0; c < 3; ++c) line[x * 4 + c] = uchar(std::lround(ch[c][y * kNoise + x] * 255.f));
            line[x * 4 + 3] = 255;
        }
    }
    return img;
}

// ---- material --------------------------------------------------------------
class Material;

class Shader : public QSGMaterialShader {
public:
    Shader() {
        setShaderFileName(VertexStage, QStringLiteral(":/galaxysim/nebula.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/galaxysim/nebula.frag.qsb"));
    }
    bool updateUniformData(RenderState& state, QSGMaterial* newMaterial, QSGMaterial* oldMaterial) override;
    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                            QSGMaterial* newMaterial, QSGMaterial* oldMaterial) override;
};

class Material : public QSGMaterial {
public:
    Material() { setFlag(Blending, true); }
    ~Material() override { delete texture; }
    QSGMaterialType* type() const override {
        static QSGMaterialType t;
        return &t;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new Shader(); }
    int compare(const QSGMaterial* other) const override { return this == other ? 0 : (this < other ? -1 : 1); }

    QSGTexture* texture = nullptr;
    // glow, dust, swell, (unused), then two vec4s of noise drift
    float params[4] = {1.f, 1.f, 0.f, 0.f};
    float drift[8] = {};
};

// Uniform block (std140): mat4 qt_Matrix, float qt_Opacity, glow, dust, swell, vec4 driftA, vec4 driftB
constexpr int kUniformSize = 112;

bool Shader::updateUniformData(RenderState& state, QSGMaterial* newMaterial, QSGMaterial*) {
    QByteArray* buf = state.uniformData();
    if (buf->size() < kUniformSize) return false;
    auto* m = static_cast<Material*>(newMaterial);
    if (state.isMatrixDirty()) {
        const QMatrix4x4 mat = state.combinedMatrix();
        std::memcpy(buf->data(), mat.constData(), 64);
    }
    if (state.isOpacityDirty()) {
        const float op = state.opacity();
        std::memcpy(buf->data() + 64, &op, 4);
    }
    std::memcpy(buf->data() + 68, m->params, 12);
    std::memcpy(buf->data() + 80, m->drift, 32);
    return true;
}

void Shader::updateSampledImage(RenderState& state, int binding, QSGTexture** texture, QSGMaterial* newMaterial, QSGMaterial*) {
    if (binding != 1) return;
    auto* m = static_cast<Material*>(newMaterial);
    if (m->texture) m->texture->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    *texture = m->texture;
}

float fract(double v) { return float(v - std::floor(v)); }

// ---- quads -------------------------------------------------------------------
struct Plume {
    float reachL = kSide, reachR = kSide, topL = 1.f, topR = 1.f;
    bool left = true, right = true;
};

void addQuad(std::vector<Vertex>& out, const Window& win, const Vertex& proto, float x0, float y0, float x1, float y1) {
    if (x1 <= x0 || y1 <= y0) return;
    const float wx = float(win.rect.x()), wy = float(win.rect.y());
    const float xs[2] = {x0, x1}, ys[2] = {y0, y1};
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            Vertex v = proto;
            v.u = xs[i];
            v.v = ys[j];
            v.x = wx + xs[i];
            v.y = wy + ys[j];
            out.push_back(v);
        }
    }
}

} // namespace

std::vector<Window> parse(const QVariantList& list) {
    std::vector<Window> out;
    out.reserve(size_t(list.size()));
    for (const QVariant& item : list) {
        const QVariantMap m = item.toMap();
        Window w;
        w.rect = QRectF(m.value(QStringLiteral("x")).toDouble(), m.value(QStringLiteral("y")).toDouble(),
                        m.value(QStringLiteral("width")).toDouble(), m.value(QStringLiteral("height")).toDouble());
        if (!(w.rect.width() > 1.0 && w.rect.height() > 1.0)) continue;
        w.active = m.value(QStringLiteral("active")).toBool();
        w.stack = m.value(QStringLiteral("stack")).toDouble();
        // FNV-1a, not qHash: qHash mixes in a per-process random seed, and the
        // same window should keep the same pattern (and test renders repeat)
        uint32_t h = 2166136261u;
        for (QChar c : m.value(QStringLiteral("id")).toString()) h = (h ^ c.unicode()) * 16777619u;
        w.seed = float(h % 10007u) / 10007.f;
        out.push_back(w);
    }
    return out;
}

QSGGeometryNode* update(QSGGeometryNode* node, QQuickWindow* window, const std::vector<Window>& windows,
                        float W, float H, bool geometryChanged, const Frame& frame) {
    if (geometryChanged || !node) {
        // Which windows to draw: those whose gas can reach this screen and whose
        // button groups are not hidden behind a window in front of them.
        const QRectF screen(0, 0, W, H);
        std::vector<int> order(windows.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return windows[a].stack < windows[b].stack; });

        std::vector<std::pair<int, Plume>> drawn;
        for (int i : order) {
            const Window& win = windows[i];
            const QRectF& r = win.rect;
            const QRectF reach(r.x() - kSide * kSlack, r.y() - kTop * kSlack,
                               r.width() + 2 * kSide * kSlack, kTop * kSlack + kBar + kDown * kSlack);
            if (!reach.intersects(screen)) continue;
            Plume p;
            const QRectF groupL(r.x(), r.y(), std::min<qreal>(kLeft, r.width()), kBar);
            const QRectF groupR(r.right() - std::min<qreal>(kRight, r.width()), r.y(), std::min<qreal>(kRight, r.width()), kBar);
            for (const Window& o : windows) {
                if (&o == &win) continue;
                const QRectF& b = o.rect;
                if (o.stack > win.stack) {
                    if (b.contains(groupL)) p.left = false;
                    if (b.contains(groupR)) p.right = false;
                }
                // Neighbours facing the sides, near the part of the side that has gas
                const float y0 = float(r.y()) - kTop, y1 = float(r.y()) + kBar + kDown;
                if (overlaps(float(b.y()), float(b.bottom()), y0, y1)) {
                    if (b.x() < r.x()) {
                        const float gap = float(r.x() - b.right());
                        if (gap > -kSide * 2) p.reachL = std::min(p.reachL, sideReach(gap));
                    }
                    if (b.right() > r.right()) {
                        const float gap = float(b.x() - r.right());
                        if (gap > -kSide * 2) p.reachR = std::min(p.reachR, sideReach(gap));
                    }
                }
                // Neighbours above either button group
                if (b.y() < r.y()) {
                    const float gap = float(r.y() - b.bottom());
                    if (gap > -kTop * 2) {
                        if (overlaps(float(b.x()), float(b.right()), float(r.x()) - kSide, float(r.x()) + kLeft + 40.f))
                            p.topL = std::min(p.topL, topFactor(gap));
                        if (overlaps(float(b.x()), float(b.right()), float(r.right()) - kRight - 40.f, float(r.right()) + kSide))
                            p.topR = std::min(p.topR, topFactor(gap));
                    }
                }
            }
            if (!p.left && !p.right) continue;
            drawn.emplace_back(i, p);
        }
        // Keep the frontmost few, and always the active window.
        while (int(drawn.size()) > kMaxWindows) {
            auto it = std::find_if(drawn.begin(), drawn.end(), [&](const auto& d) { return !windows[d.first].active; });
            if (it == drawn.end()) it = drawn.begin();
            drawn.erase(it);
        }

        std::vector<Vertex> verts;
        verts.reserve(drawn.size() * 16);
        for (const auto& [i, p] : drawn) {
            const Window& win = windows[i];
            const float w = float(win.rect.width());
            // Inactive windows spill less
            const float scale = win.active ? 1.f : 0.6f;
            Vertex proto{};
            proto.w = w;
            proto.active = win.active ? 1.f : 0.f;
            proto.seed = win.seed;
            proto.groups = (p.left ? 1.f : 0.f) + (p.right ? 2.f : 0.f);
            proto.reachL = p.reachL * scale;
            proto.reachR = p.reachR * scale;
            proto.topL = p.topL * scale;
            proto.topR = p.topR * scale;
            const float mid = 0.5f * w;
            const float sideL = proto.reachL * kSlack, sideR = proto.reachR * kSlack;
            // Along the top edge: on a long bar the left plume runs to the end of
            // its tail and the right one from the start of its own, with no gas
            // between them. On a short bar the two meet in the middle and share
            // one top reach, so the halves join without a step.
            const bool shortBar = w < kLeft + kTailL + kRight + kTailR;
            if (shortBar) proto.topL = proto.topR = std::min(proto.topL, proto.topR);
            const float endL = shortBar ? mid : kLeft + kTailL;
            const float startR = shortBar ? mid : w - kRight - kTailR;
            const float topL = -kTop * kSlack * proto.topL, topR = -kTop * kSlack * proto.topR;
            if (p.left || shortBar) addQuad(verts, win, proto, -sideL, topL, endL, kBar);
            if (p.right || shortBar) addQuad(verts, win, proto, startR, topR, w + sideR, kBar);
            // Down the free sides, below the bar
            if (p.left && sideL > 0.5f) addQuad(verts, win, proto, -sideL, kBar, 0.f, kBar + kDown * kSlack);
            if (p.right && sideR > 0.5f) addQuad(verts, win, proto, w, kBar, w + sideR, kBar + kDown * kSlack);
        }

        const int quads = int(verts.size() / 4);
        if (quads == 0) {
            if (node && node->parent()) node->parent()->removeChildNode(node);
            delete node;
            return nullptr;
        }
        if (!node) {
            node = new QSGGeometryNode();
            auto* mat = new Material();
            mat->texture = window->createTextureFromImage(noiseImage());
            mat->texture->setFiltering(QSGTexture::Linear);
            // the shader reads the finer noise layers from smaller mip levels
            mat->texture->setMipmapFiltering(QSGTexture::Linear);
            mat->texture->setHorizontalWrapMode(QSGTexture::Repeat);
            mat->texture->setVerticalWrapMode(QSGTexture::Repeat);
            node->setMaterial(mat);
            node->setFlag(QSGNode::OwnsMaterial, true);
        }
        auto* geo = new QSGGeometry(attributes(), quads * 4, quads * 6, QSGGeometry::UnsignedShortType);
        geo->setDrawingMode(QSGGeometry::DrawTriangles);
        std::memcpy(geo->vertexData(), verts.data(), verts.size() * sizeof(Vertex));
        auto* idx = geo->indexDataAsUShort();
        for (int q = 0; q < quads; ++q) {
            const quint16 v = quint16(q * 4);
            const quint16 tri[6] = {v, quint16(v + 1), quint16(v + 2), quint16(v + 2), quint16(v + 1), quint16(v + 3)};
            std::memcpy(idx + q * 6, tri, sizeof(tri));
        }
        node->setGeometry(geo);
        node->setFlag(QSGNode::OwnsGeometry, true);
        node->markDirty(QSGNode::DirtyGeometry);
    }

    auto* mat = static_cast<Material*>(node->material());
    // Slow drift of the gas, in noise-texture units; kept in 0..1 with full
    // precision however long the clock has been running (the texture tiles).
    const double t = frame.time;
    const float drift[8] = {fract(t * 0.0041), fract(t * -0.0027), fract(t * -0.0033), fract(t * -0.0049),
                            fract(t * 0.0057), fract(t * 0.0023), fract(t * -0.0061), fract(t * 0.0044)};
    const float params[4] = {frame.glow, frame.dust, frame.swell, 0.f};
    if (std::memcmp(mat->drift, drift, sizeof(drift)) != 0 || std::memcmp(mat->params, params, sizeof(params)) != 0) {
        std::memcpy(mat->drift, drift, sizeof(drift));
        std::memcpy(mat->params, params, sizeof(params));
        node->markDirty(QSGNode::DirtyMaterial);
    }
    return node;
}

} // namespace nebula
