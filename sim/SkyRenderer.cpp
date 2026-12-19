// SPDX-License-Identifier: MIT
#include "SkyRenderer.h"
#include <QImage>
#include <QMatrix4x4>
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGTexture>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sky {
namespace {

constexpr float kPi  = 3.14159265358979323846f;
constexpr float kTau = 6.28318530717958647692f;

// ---- Procedural 3D haze texture (512x256 Grayscale8 = 128 KiB) --------------
// Matches fbm3(dir * 9.7 + 42.) in shaders/sky.frag exactly.
constexpr int kHazeW = 512;
constexpr int kHazeH = 256;

inline float fractf(float x) { return x - std::floor(x); }

float hash3(float x, float y, float z) {
    float px = fractf(x * 0.1031f);
    float py = fractf(y * 0.1031f);
    float pz = fractf(z * 0.1031f);
    const float d = px * (pz + 31.32f) + py * (py + 31.32f) + pz * (px + 31.32f);
    px += d; py += d; pz += d;
    return fractf((px + py) * pz);
}

float noise3(float x, float y, float z) {
    const float ix = std::floor(x), iy = std::floor(y), iz = std::floor(z);
    float fx = x - ix, fy = y - iy, fz = z - iz;
    fx = fx * fx * (3.f - 2.f * fx);
    fy = fy * fy * (3.f - 2.f * fy);
    fz = fz * fz * (3.f - 2.f * fz);
    auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
    const float n000 = hash3(ix,       iy,       iz);
    const float n100 = hash3(ix + 1.f, iy,       iz);
    const float n010 = hash3(ix,       iy + 1.f, iz);
    const float n110 = hash3(ix + 1.f, iy + 1.f, iz);
    const float n001 = hash3(ix,       iy,       iz + 1.f);
    const float n101 = hash3(ix + 1.f, iy,       iz + 1.f);
    const float n011 = hash3(ix,       iy + 1.f, iz + 1.f);
    const float n111 = hash3(ix + 1.f, iy + 1.f, iz + 1.f);
    return mix(mix(mix(n000, n100, fx), mix(n010, n110, fx), fy),
               mix(mix(n001, n101, fx), mix(n011, n111, fx), fy), fz);
}

float fbm3(float x, float y, float z) {
    float v = 0.f, a = 0.5f;
    for (int i = 0; i < 4; ++i) {
        v += a * noise3(x, y, z);
        const float nx = y * 2.03f + 17.3f;
        const float ny = z * 2.03f + 17.3f;
        const float nz = x * 2.03f + 17.3f;
        x = nx; y = ny; z = nz;
        a *= 0.5f;
    }
    return v;
}

const QImage& hazeImage() {
    static QImage img;
    if (!img.isNull()) return img;
    img = QImage(kHazeW, kHazeH, QImage::Format_Grayscale8);
    for (int y = 0; y < kHazeH; ++y) {
        uchar* row = img.scanLine(y);
        const float lat = ((float(y) + 0.5f) / float(kHazeH) - 0.5f) * kPi;
        const float cLat = std::cos(lat), sLat = std::sin(lat);
        for (int x = 0; x < kHazeW; ++x) {
            const float lon = ((float(x) + 0.5f) / float(kHazeW) - 0.5f) * kTau;
            const float dx = std::sin(lon) * cLat;
            const float dy = sLat;
            const float dz = std::cos(lon) * cLat;
            const float h = std::clamp(fbm3(dx * 9.7f + 42.f, dy * 9.7f + 42.f, dz * 9.7f + 42.f), 0.f, 1.f);
            row[x] = uchar(std::lround(h * 255.f));
        }
    }
    return img;
}

// ---- Vertex formats ---------------------------------------------------------
struct BgVertex { float x, y, u, v; };
const QSGGeometry::AttributeSet& bgAttributes() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),
        QSGGeometry::Attribute::create(1, 2, QSGGeometry::FloatType, false),
    };
    static QSGGeometry::AttributeSet set = { 2, sizeof(BgVertex), attrs };
    return set;
}

const QSGGeometry::AttributeSet& idAttributes() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 1, QSGGeometry::FloatType, true),
    };
    static QSGGeometry::AttributeSet set = { 1, sizeof(float), attrs };
    return set;
}

// ---- Uniform layouts (std140) -----------------------------------------------
struct BgUniforms {
    float matrix[16];     // offset 0
    float opacity;        // offset 64
    float brightness;     // offset 68
    float focal;          // offset 72
    float starCount;           // offset 76
    float resAndFlags[4]; // offset 80
    float canvas[4];      // offset 96
    float camBasis[16];   // offset 112 -> total 176 bytes
};

struct StarUniforms {
    float matrix[16];     // offset 0
    float opacity;        // offset 64
    float brightness;     // offset 68
    float focal;          // offset 72
    float sceneScale;     // offset 76
    float resAndPort[4];  // offset 80
    float canvas[4];      // offset 96
    float camBasis[16];   // offset 112
    float layerGrid[16];  // offset 176 (4 x vec4)
    float layerMeta[16];  // offset 240 (4 x vec4)
    float layerExtra[16]; // offset 304 (4 x vec4) -> total 368 bytes
};

// ---- Materials & Shaders ----------------------------------------------------
class SkyBgMaterial;
class SkyStarMaterial;

class SkyBgShader : public QSGMaterialShader {
public:
    SkyBgShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/galaxysim/skybg.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/galaxysim/skybg.frag.qsb"));
    }
    bool updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) override;
    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                            QSGMaterial* newMat, QSGMaterial*) override;
};

class SkyBgMaterial : public QSGMaterial {
public:
    SkyBgMaterial() {
        setFlag(Blending, false);
        setFlag(NoBatching, true);
    }
    ~SkyBgMaterial() override { delete hazeTex; }
    QSGMaterialType* type() const override { static QSGMaterialType t; return &t; }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new SkyBgShader(); }
    int compare(const QSGMaterial* o) const override { return this == o ? 0 : (this < o ? -1 : 1); }

    QSGTexture* hazeTex = nullptr; // owned here, also borrowed by SkyStarMaterial on the same root
    BgUniforms u{};
};

bool SkyBgShader::updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) {
    QByteArray* buf = state.uniformData();
    if (buf->size() < int(sizeof(BgUniforms))) return false;
    auto* m = static_cast<SkyBgMaterial*>(newMat);
    if (state.isMatrixDirty()) {
        const QMatrix4x4 mat = state.combinedMatrix();
        std::memcpy(m->u.matrix, mat.constData(), 64);
    }
    if (state.isOpacityDirty()) m->u.opacity = state.opacity();
    std::memcpy(buf->data(), &m->u, sizeof(BgUniforms));
    return true;
}

void SkyBgShader::updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                                     QSGMaterial* newMat, QSGMaterial*) {
    if (binding != 1) return;
    auto* m = static_cast<SkyBgMaterial*>(newMat);
    if (m->hazeTex) m->hazeTex->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    *texture = m->hazeTex;
}

class SkyStarShader : public QSGMaterialShader {
public:
    SkyStarShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/galaxysim/skystar.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/galaxysim/skystar.frag.qsb"));
    }
    bool updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) override;
    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                            QSGMaterial* newMat, QSGMaterial*) override;
};

class SkyStarMaterial : public QSGMaterial {
public:
    SkyStarMaterial() {
        setFlag(Blending, true);
        setFlag(NoBatching, true);
    }
    QSGMaterialType* type() const override { static QSGMaterialType t; return &t; }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new SkyStarShader(); }
    int compare(const QSGMaterial* o) const override { return this == o ? 0 : (this < o ? -1 : 1); }

    QSGTexture* hazeTex = nullptr; // borrowed from sibling SkyBgMaterial
    StarUniforms u{};
};

bool SkyStarShader::updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) {
    QByteArray* buf = state.uniformData();
    if (buf->size() < int(sizeof(StarUniforms))) return false;
    auto* m = static_cast<SkyStarMaterial*>(newMat);
    if (state.isMatrixDirty()) {
        const QMatrix4x4 mat = state.combinedMatrix();
        std::memcpy(m->u.matrix, mat.constData(), 64);
    }
    if (state.isOpacityDirty()) m->u.opacity = state.opacity();
    std::memcpy(buf->data(), &m->u, sizeof(StarUniforms));
    return true;
}

void SkyStarShader::updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                                       QSGMaterial* newMat, QSGMaterial*) {
    if (binding != 1) return;
    auto* m = static_cast<SkyStarMaterial*>(newMat);
    if (m->hazeTex) m->hazeTex->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    *texture = m->hazeTex;
}

struct SkyRootNode : public QSGNode {
    QSGGeometryNode* bgNode = nullptr;
    QSGGeometryNode* starNode = nullptr;
    float lastW = -1.f, lastH = -1.f;
    int lowFrames = 0;
};

// Coarse geometric buckets so Mesa's BO cache never accumulates intermediate sizes.
void ensureStaticIdGeometry(QSGGeometryNode* node, int want, int& lowFrames) {
    static constexpr int kBuckets[] = { 131072, 262144, 524288, 786432, 1048576, 2097152, 4194304 };
    QSGGeometry* geo = node->geometry();
    const int have = geo ? geo->vertexCount() : 0;
    if (want <= 0) {
        if (have > 1) {
            geo = new QSGGeometry(idAttributes(), 1);
            geo->setDrawingMode(QSGGeometry::DrawPoints);
            geo->setVertexDataPattern(QSGGeometry::StaticPattern);
            *static_cast<float*>(geo->vertexData()) = 0.f;
            node->setGeometry(geo);
            node->setFlag(QSGNode::OwnsGeometry, true);
            node->markDirty(QSGNode::DirtyGeometry);
        }
        lowFrames = 0;
        return;
    }
    int cap = kBuckets[0];
    for (int b : kBuckets) { cap = b; if (b >= want) break; }
    while (cap < want) cap <<= 1;
    if (geo && have >= want) {
        if (have > cap && want * 2 < have) {
            if (++lowFrames < 240) return;
        } else {
            lowFrames = 0;
            return;
        }
    }
    lowFrames = 0;
    geo = new QSGGeometry(idAttributes(), cap);
    geo->setDrawingMode(QSGGeometry::DrawPoints);
    geo->setVertexDataPattern(QSGGeometry::StaticPattern);
    auto* out = static_cast<float*>(geo->vertexData());
    for (int i = 0; i < cap; ++i) out[i] = float(i);
    node->setGeometry(geo);
    node->setFlag(QSGNode::OwnsGeometry, true);
    node->markDirty(QSGNode::DirtyGeometry);
}

// Compute tight (lon, lat) bounds of the screen frustum by sampling its perimeter.
// Handles +-180 deg wrapping cleanly by computing unwrapped angular deltas from centre.
struct SkyBounds {
    float lonMin = 0.f, lonMax = 0.f; // radians, continuous around centre lon
    float latMin = 0.f, latMax = 0.f; // radians
    bool nearPole = false;
};

SkyBounds computeBounds(const Params& p, float sceneScale, bool portrait) {
    const float focal = p.cam.distance * p.cam.zoom;
    const float cx = float(p.canvas.x()), cy = float(p.canvas.y());
    const float cw = float(p.canvas.width()), ch = float(p.canvas.height());

    auto rayDir = [&](float sx, float sy) -> Vec3 {
        float px = (sx - cx - 0.5f * cw) / sceneScale;
        float py = (sy - cy - 0.5f * ch) / sceneScale;
        const float vx = portrait ? py : px;
        const float vy = portrait ? -px : py;
        Vec3 d{
            p.cam.right.x * vx + p.cam.down.x * vy - p.cam.back.x * focal,
            p.cam.right.y * vx + p.cam.down.y * vy - p.cam.back.y * focal,
            p.cam.right.z * vx + p.cam.down.z * vy - p.cam.back.z * focal,
        };
        const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        return l > 1e-7f ? Vec3{d.x / l, d.y / l, d.z / l} : Vec3{0.f, 0.f, -1.f};
    };

    const Vec3 mid = rayDir(0.5f * p.width, 0.5f * p.height);
    const float lon0 = std::atan2(mid.x, mid.z);
    const float lat0 = std::asin(std::clamp(mid.y, -1.f, 1.f));

    SkyBounds b{ lon0, lon0, lat0, lat0, false };
    constexpr int kSteps = 16;
    auto visit = [&](float sx, float sy) {
        const Vec3 d = rayDir(sx, sy);
        const float lat = std::asin(std::clamp(d.y, -1.f, 1.f));
        const float lon = std::atan2(d.x, d.z);
        float dLon = lon - lon0;
        if (dLon > kPi) dLon -= kTau;
        else if (dLon < -kPi) dLon += kTau;
        b.lonMin = std::min(b.lonMin, lon0 + dLon);
        b.lonMax = std::max(b.lonMax, lon0 + dLon);
        b.latMin = std::min(b.latMin, lat);
        b.latMax = std::max(b.latMax, lat);
    };
    for (int i = 0; i <= kSteps; ++i) {
        const float t = float(i) / float(kSteps);
        visit(t * p.width, 0.f);
        visit(t * p.width, p.height);
        visit(0.f, t * p.height);
        visit(p.width, t * p.height);
    }
    // Near a world pole longitude spreads across 360 deg; fall back to fragment stars there.
    if (b.latMax > 1.32f || b.latMin < -1.32f || (b.lonMax - b.lonMin) > 2.6f)
        b.nearPole = true;
    return b;
}

} // namespace

QSGNode* update(QSGNode* oldNode, QQuickWindow* window, const Params& p) {
    auto* root = static_cast<SkyRootNode*>(oldNode);
    if (!root) {
        root = new SkyRootNode();

        root->bgNode = new QSGGeometryNode();
        auto* bgMat = new SkyBgMaterial();
        if (window) {
            bgMat->hazeTex = window->createTextureFromImage(hazeImage(), QQuickWindow::TextureIsOpaque);
            bgMat->hazeTex->setFiltering(QSGTexture::Linear);
            bgMat->hazeTex->setHorizontalWrapMode(QSGTexture::Repeat);
            bgMat->hazeTex->setVerticalWrapMode(QSGTexture::ClampToEdge);
        }
        root->bgNode->setMaterial(bgMat);
        root->bgNode->setFlag(QSGNode::OwnsMaterial, true);
        auto* bgGeo = new QSGGeometry(bgAttributes(), 4);
        bgGeo->setDrawingMode(QSGGeometry::DrawTriangleStrip);
        bgGeo->setVertexDataPattern(QSGGeometry::StaticPattern);
        root->bgNode->setGeometry(bgGeo);
        root->bgNode->setFlag(QSGNode::OwnsGeometry, true);

        root->starNode = new QSGGeometryNode();
        auto* starMat = new SkyStarMaterial();
        starMat->hazeTex = bgMat->hazeTex;
        root->starNode->setMaterial(starMat);
        root->starNode->setFlag(QSGNode::OwnsMaterial, true);
        auto* starGeo = new QSGGeometry(idAttributes(), 1);
        starGeo->setDrawingMode(QSGGeometry::DrawPoints);
        starGeo->setVertexDataPattern(QSGGeometry::StaticPattern);
        *static_cast<float*>(starGeo->vertexData()) = 0.f;
        root->starNode->setGeometry(starGeo);
        root->starNode->setFlag(QSGNode::OwnsGeometry, true);

        root->appendChildNode(root->bgNode);
        root->appendChildNode(root->starNode);
    }

    if (p.width < 1.f || p.height < 1.f) return root;

    if (root->lastW != p.width || root->lastH != p.height) {
        root->lastW = p.width;
        root->lastH = p.height;
        auto* v = static_cast<BgVertex*>(root->bgNode->geometry()->vertexData());
        v[0] = { 0.f,     0.f,      0.f, 0.f };
        v[1] = { p.width, 0.f,      1.f, 0.f };
        v[2] = { 0.f,     p.height, 0.f, 1.f };
        v[3] = { p.width, p.height, 1.f, 1.f };
        root->bgNode->markDirty(QSGNode::DirtyGeometry);
    }

    const QRectF cv = (p.canvas.width() >= 1.0 && p.canvas.height() >= 1.0) ? p.canvas : QRectF(0, 0, p.width, p.height);
    const float cw = float(cv.width()), ch = float(cv.height());
    const bool portrait = cw < ch;
    const float sceneScale = std::min(std::max(cw, ch) / 1.81f, std::min(cw, ch));
    const float focal = p.cam.distance * p.cam.zoom;

    Params eff = p;
    eff.canvas = cv;
    const SkyBounds bounds = computeBounds(eff, sceneScale, portrait);

    const CameraPose& c = p.cam;
    const QMatrix4x4 basis(c.right.x, c.down.x, c.back.x, 0.f,
                           c.right.y, c.down.y, c.back.y, 0.f,
                           c.right.z, c.down.z, c.back.z, 0.f,
                           0.f,       0.f,      0.f,      1.f);

    auto* bgMat = static_cast<SkyBgMaterial*>(root->bgNode->material());
    BgUniforms newBg = bgMat->u;
    newBg.brightness = p.brightness;
    newBg.focal = focal;
    newBg.starCount = p.starCount;
    newBg.resAndFlags[0] = p.width;
    newBg.resAndFlags[1] = p.height;
    newBg.resAndFlags[2] = portrait ? 1.f : 0.f;
    newBg.resAndFlags[3] = bounds.nearPole ? 1.f : 0.f;
    newBg.canvas[0] = float(cv.x());
    newBg.canvas[1] = float(cv.y());
    newBg.canvas[2] = cw;
    newBg.canvas[3] = ch;
    std::memcpy(newBg.camBasis, basis.constData(), 64);
    // Populate the 4 spherical background star layers for GPU vertex-pull.
    struct LayerDef { float shift, cells, amount, soft, gain; };
    static constexpr LayerDef kLayers[4] = {
        { 0.419f, 6320.f, 0.120f, 0.92f, 0.12f },
        { 0.000f, 3160.f, 0.100f, 0.77f, 0.34f },
        { 0.137f, 1264.f, 0.090f, 0.67f, 0.60f },
        { 0.291f,  550.f, 0.075f, 0.68f, 0.56f },
    };

    auto* starMat = static_cast<SkyStarMaterial*>(root->starNode->material());
    StarUniforms newSt = starMat->u;
    newSt.brightness = p.brightness;
    newSt.focal = focal;
    newSt.sceneScale = sceneScale;
    newSt.resAndPort[0] = p.width;
    newSt.resAndPort[1] = p.height;
    newSt.resAndPort[2] = portrait ? 1.f : 0.f;
    newSt.canvas[0] = float(cv.x());
    newSt.canvas[1] = float(cv.y());
    newSt.canvas[2] = cw;
    newSt.canvas[3] = ch;
    std::memcpy(newSt.camBasis, basis.constData(), 64);

    int totalVerts = 0;
    if (!bounds.nearPole) {
        for (int i = 0; i < 4; ++i) {
            const LayerDef& L = kLayers[i];
            const int ix0 = int(std::floor((bounds.lonMin / kTau + L.shift) * L.cells)) - 1;
            const int ix1 = int(std::floor((bounds.lonMax / kTau + L.shift) * L.cells)) + 1;
            const int iy0 = int(std::floor((bounds.latMin / kTau + L.shift) * L.cells)) - 1;
            const int iy1 = int(std::floor((bounds.latMax / kTau + L.shift) * L.cells)) + 1;
            const int nx = std::max(1, std::min(int(L.cells), ix1 - ix0 + 1));
            const int ny = std::max(1, iy1 - iy0 + 1);
            // One primary and three faint candidates (skyfield.glsl).
            const int verts = nx * ny * 4;
            // Very wide frusta can exceed the precision of float vertex IDs.
            if (totalVerts + verts > (1 << 23)) {
                newBg.resAndFlags[3] = 1.f;
                totalVerts = 0;
                break;
            }
            const float ixWrapMin = std::floor((-0.5f + L.shift) * L.cells);

            newSt.layerGrid[i * 4 + 0] = float(ix0);
            newSt.layerGrid[i * 4 + 1] = float(iy0);
            newSt.layerGrid[i * 4 + 2] = float(nx);
            newSt.layerGrid[i * 4 + 3] = float(totalVerts);

            newSt.layerMeta[i * 4 + 0] = L.cells;
            newSt.layerMeta[i * 4 + 1] = L.shift;
            newSt.layerMeta[i * 4 + 2] = L.amount;
            newSt.layerMeta[i * 4 + 3] = L.soft;

            totalVerts += verts;
            newSt.layerExtra[i * 4 + 0] = L.gain;
            newSt.layerExtra[i * 4 + 1] = ixWrapMin;
            newSt.layerExtra[i * 4 + 2] = float(totalVerts);
            newSt.layerExtra[i * 4 + 3] = p.starCount;
        }
    }
    if (std::memcmp(&newBg.brightness, &bgMat->u.brightness, sizeof(BgUniforms) - 68) != 0) {
        std::memcpy(&bgMat->u.brightness, &newBg.brightness, sizeof(BgUniforms) - 68);
        root->bgNode->markDirty(QSGNode::DirtyMaterial);
    }

    newSt.resAndPort[3] = float(totalVerts);

    ensureStaticIdGeometry(root->starNode, totalVerts, root->lowFrames);
    if (std::memcmp(&newSt.brightness, &starMat->u.brightness, sizeof(StarUniforms) - 68) != 0) {
        std::memcpy(&starMat->u.brightness, &newSt.brightness, sizeof(StarUniforms) - 68);
        root->starNode->markDirty(QSGNode::DirtyMaterial);
    }
    return root;
}

} // namespace sky
