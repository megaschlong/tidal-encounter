// SPDX-License-Identifier: MIT
#include "GalaxySimItem.h"
#include "SkyRenderer.h"
#include <QLineF>
#include <QImage>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGTexture>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#ifdef __linux__
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#endif

namespace {
constexpr float kTau = 6.28318530717958647692f;

// Compact quad vertex for soft volumetric clouds, dark dust and knot glows (28 B vs 40 B).
struct ParticleVertex {
    float x, y;
    float u, v;
    uint8_t r, g, b, absorb;
    float a, sharp;
};

static const QSGGeometry::AttributeSet& particleAttributeSet() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),          // pos
        QSGGeometry::Attribute::create(1, 2, QSGGeometry::FloatType, false),         // uv
        QSGGeometry::Attribute::create(2, 4, QSGGeometry::UnsignedByteType, false),  // colorAbsorb (normalized)
        QSGGeometry::Attribute::create(3, 2, QSGGeometry::FloatType, false),         // alphaSharp
    };
    static QSGGeometry::AttributeSet set = { 4, sizeof(ParticleVertex), attrs };
    return set;
}

// Static vertex-ID attribute for GPU vertex-pull one-pixel stars (4 bytes/vertex, uploaded once).
static const QSGGeometry::AttributeSet& starIdAttributeSet() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 1, QSGGeometry::FloatType, true),
    };
    static QSGGeometry::AttributeSet set = { 1, sizeof(float), attrs };
    return set;
}

// Soft sprites (particle.vert/.frag), premultiplied blending.
class ParticleMaterial : public QSGMaterial {
public:
    ParticleMaterial() {
        setFlag(Blending, true);
    }
    QSGMaterialType* type() const override {
        static QSGMaterialType t;
        return &t;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial* other) const override {
        return this == other ? 0 : (this < other ? -1 : 1);
    }
};

class ParticleMaterialShader : public QSGMaterialShader {
public:
    ParticleMaterialShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/galaxysim/particle.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/galaxysim/particle.frag.qsb"));
    }

    bool updateUniformData(RenderState& state, QSGMaterial*, QSGMaterial*) override {
        QByteArray* buf = state.uniformData();
        if (buf->size() < 68) return false;
        bool changed = false;
        if (state.isMatrixDirty()) {
            const QMatrix4x4 m = state.combinedMatrix();
            std::memcpy(buf->data(), m.constData(), 64);
            changed = true;
        }
        if (state.isOpacityDirty()) {
            const float op = state.opacity();
            std::memcpy(buf->data() + 64, &op, 4);
            changed = true;
        }
        return changed;
    }
};

QSGMaterialShader* ParticleMaterial::createShader(QSGRendererInterface::RenderMode) const {
    return new ParticleMaterialShader();
}

// GPU vertex-pull one-pixel stars (star.vert/.frag).
struct StarPullUniforms {
    float matrix[16];     // 0..63
    float opacity;        // 64..67
    float texInvW;        // 68..71
    float texInvH;        // 72..75
    float texW;           // 76..79
    float screen[4];      // 80..95  (W, H, 1/devX, 1/devY)
    float counts[4];      // 96..111 (soloEnd, softEnd, totalVerts, starStride)
    float texBases[4];    // 112..127 (soloTexBase, softTexBase, cloudTexBase, chunkTexBase)
    float softParams[4];  // 128..143 (softCount, cloudPad, brightLift, brightCut)
};

class StarPullMaterial;

class StarPullShader : public QSGMaterialShader {
public:
    StarPullShader() {
        setShaderFileName(VertexStage, QStringLiteral(":/galaxysim/star.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/galaxysim/star.frag.qsb"));
    }
    bool updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) override;
    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                            QSGMaterial* newMat, QSGMaterial*) override;
};

class StarPullMaterial : public QSGMaterial {
public:
    StarPullMaterial() {
        setFlag(Blending, true);
        setFlag(NoBatching, true);
    }
    QSGMaterialType* type() const override {
        static QSGMaterialType t;
        return &t;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override {
        return new StarPullShader();
    }
    int compare(const QSGMaterial* other) const override {
        return this == other ? 0 : (this < other ? -1 : 1);
    }
    QSGTexture* dataTex = nullptr; // owned by SimRootNode, shared by all batches
    StarPullUniforms u{};
};

bool StarPullShader::updateUniformData(RenderState& state, QSGMaterial* newMat, QSGMaterial*) {
    QByteArray* buf = state.uniformData();
    if (buf->size() < int(sizeof(StarPullUniforms))) return false;
    auto* m = static_cast<StarPullMaterial*>(newMat);
    const QMatrix4x4 mat = state.combinedMatrix();
    std::memcpy(m->u.matrix, mat.constData(), 64);
    m->u.opacity = state.opacity();
    std::memcpy(buf->data(), &m->u, sizeof(StarPullUniforms));
    return true;
}

void StarPullShader::updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                                        QSGMaterial* newMat, QSGMaterial*) {
    if (binding != 1) return;
    auto* m = static_cast<StarPullMaterial*>(newMat);
    if (m->dataTex) m->dataTex->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    *texture = m->dataTex;
}

struct StarBatch : public QSGGeometryNode {
    StarBatch() {
        setMaterial(new StarPullMaterial());
        setFlag(OwnsMaterial, true);
    }
    int lowFrames = 0;
};

struct SimRootNode : public QSGNode {
    int layer = -1;
    QSGNode* skyNode = nullptr;
    QSGGeometryNode* dustNode = nullptr;
    QSGGeometryNode* starNode = nullptr;  // soft sprites that are not clouds (jet clouds, knots' glows)
    QSGNode* points = nullptr; // children are GPU vertex-pull StarBatches
    std::unique_ptr<QSGTexture> pointTexture;
    QSGGeometryNode* nebulaNode = nullptr; // window nebulae, only while there are some
    float nebulaW = 0.f, nebulaH = 0.f;
    QImage pointImg; // reusable 1024 x H RGBA8888_Premultiplied packing buffer
    int dustLowFrames = 0;
    int starLowFrames = 0;
};

inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline float len3(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline Vec3 sub3(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Fast linear-interpolated sine table (4096 entries, < 1e-6 error) for per-star shimmer & dust pulse.
inline float fastSin(float rad) {
    static const auto tbl = [] {
        std::array<float, 4097> t{};
        for (int i = 0; i <= 4096; ++i) t[i] = std::sin(kTau * float(i) / 4096.f);
        return t;
    }();
    float x = rad * (4096.f / kTau);
    x -= std::floor(x * (1.f / 4096.f)) * 4096.f;
    const int i = int(x) & 4095;
    return tbl[i] + (tbl[i + 1] - tbl[i]) * (x - float(int(x)));
}

inline uint8_t toU8(float v) {
    return uint8_t(clampf(v, 0.f, 1.f) * 255.f + 0.5f);
}

inline uint16_t encodeU16(float v, float lo, float span) {
    const float t = clampf((v - lo) / span, 0.f, 1.f);
    return uint16_t(t * 65535.f + 0.5f);
}

inline uint16_t encodeLightU16(float light) {
    if (light <= 0.f) return 0u;
    const float u = std::sqrt(light / (1.f + light));
    return uint16_t(clampf(u, 0.f, 1.f) * 65535.f + 0.5f);
}

// Conservative effective radius for smooth volumetric sprites (sharp <= 4.2) where
// exp(-3 r^2) * (1 - smoothstep(0.68, 1.0, r^2)) * alpha drops below 0.0014 (~0.35/255).
// Scaling both quad vertices and UVs by r_eff preserves the exact shader curve inside
// while avoiding rasterizing the outer zero-contribution skirt.
float tightCloudRadius(float alpha) {
    static const auto lut = [] {
        std::array<float, 257> t{};
        constexpr float kEps = 0.0014f;
        for (int i = 0; i <= 256; ++i) {
            const float a = float(i) / 256.f; // covers alpha in [0, 1]
            if (a <= kEps) { t[i] = 0.25f; continue; }
            // Binary search r2 in [0, 1] where kernel(r2) * a == kEps
            float lo = 0.f, hi = 1.f;
            for (int it = 0; it < 20; ++it) {
                const float mid = 0.5f * (lo + hi);
                const float k = std::exp(-3.f * mid) * (1.f - smoothstep(0.68f, 1.f, mid));
                if (k * a > kEps) lo = mid; else hi = mid;
            }
            t[i] = std::min(1.f, std::sqrt(hi) + 0.01f);
        }
        return t;
    }();
    if (alpha >= 0.99f) return 1.f;
    const int idx = std::min(256, int(std::max(alpha, 0.f) * 256.f + 1.f));
    return lut[idx];
}

// How a galaxy answers sound at audio reaction 1.
constexpr float kPulseLift      = 0.035f;
constexpr float kPulseSwell     = 0.020f;
constexpr float kPulseGlint     = 0.22f;
constexpr float kPulseGlowFlare = 0.18f;
constexpr float kPulseGlowSwell = 0.04f;
constexpr float kPulsePace      = 0.25f;
constexpr float kNebulaGlow     = 0.18f;
constexpr float kNebulaSwell    = 0.06f;

// ---- Optional 3D-accelerated game auto-pause (Linux /proc DRM fdinfo) ------
// Polled at most once every 2 seconds only when enabled; skips desktop, browser,
// compositor, media and remote-desktop processes. Triggers when another user
// process holds >= 256 MiB VRAM AND sustains >= 150 ms/s of 3D GPU engine time.
class GameDetector {
public:
    bool isGameActive() {
#ifndef __linux__
        return false;
#else
        if (!m_clock.isValid()) {
            m_clock.start();
            sample();
            return false;
        }
        const qint64 elapsedMs = m_clock.elapsed();
        if (elapsedMs < 2000) return m_active;
        m_clock.restart();
        const bool busy = sample(double(elapsedMs) * 0.001);
        if (busy) {
            m_idleStreak = 0;
            m_active = true;
        } else if (m_active) {
            if (++m_idleStreak >= 2) { // ~4s hysteresis before resuming
                m_active = false;
                m_idleStreak = 0;
            }
        }
        return m_active;
#endif
    }

    void reset() {
        m_prevGfx.clear();
        m_active = false;
        m_idleStreak = 0;
        m_clock.invalidate();
    }

private:
#ifdef __linux__
    static bool isDesktopApp(const char* comm) {
        static const char* const kSkip[] = {
            "plasmashell", "kwin_wayland", "kwin_x11", "Xwayland", "kded6",
            "firefox", "firefox-esr", "Web Content", "RDD Process", "Isolated Web Co",
            "chrome", "chromium", "electron", "GPU Process", "discord", "Discord",
            "signal-desktop", "vlc", "mpv", "obs", "ffmpeg",
            "sdl-freerdp", "xfreerdp", "galaxy-preview", "krunner", "spectacle",
            "code", "vscodium", "alacritty", "kitty", "konsole", "wezterm", "ghostty"
        };
        for (const char* s : kSkip)
            if (std::strcmp(comm, s) == 0) return true;
        return false;
    }

    bool sample(double dtSec = 0.0) {
        const uid_t myUid = ::getuid();
        const pid_t myPid = ::getpid();
        DIR* proc = ::opendir("/proc");
        if (!proc) return false;

        std::unordered_map<int, uint64_t> curGfx;
        bool foundGame = false;
        char path[320], comm[64], line[256];

        while (dirent* de = ::readdir(proc)) {
            if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
            const int pid = std::atoi(de->d_name);
            if (pid <= 1 || pid == int(myPid)) continue;

            std::snprintf(path, sizeof(path), "/proc/%d", pid);
            struct stat st{};
            if (::stat(path, &st) != 0 || st.st_uid != myUid) continue;

            std::snprintf(path, sizeof(path), "/proc/%d/comm", pid);
            FILE* cf = std::fopen(path, "r");
            if (!cf) continue;
            comm[0] = '\0';
            if (std::fgets(comm, sizeof(comm), cf)) {
                size_t l = std::strlen(comm);
                while (l > 0 && (comm[l - 1] == '\n' || comm[l - 1] == '\r')) comm[--l] = '\0';
            }
            std::fclose(cf);
            if (!comm[0] || isDesktopApp(comm)) continue;

            std::snprintf(path, sizeof(path), "/proc/%d/fdinfo", pid);
            DIR* fdd = ::opendir(path);
            if (!fdd) continue;
            uint64_t maxVramKiB = 0;
            uint64_t maxGfxNs = 0;
            while (dirent* fde = ::readdir(fdd)) {
                if (fde->d_name[0] == '.') continue;
                std::snprintf(path, sizeof(path), "/proc/%d/fdinfo/%s", pid, fde->d_name);
                FILE* ff = std::fopen(path, "r");
                if (!ff) continue;
                while (std::fgets(line, sizeof(line), ff)) {
                    uint64_t val = 0;
                    if (std::strncmp(line, "drm-memory-vram:", 16) == 0) {
                        if (std::sscanf(line + 16, "%llu", reinterpret_cast<unsigned long long*>(&val)) == 1)
                            maxVramKiB = std::max(maxVramKiB, val);
                    } else if (std::strncmp(line, "drm-engine-gfx:", 15) == 0) {
                        if (std::sscanf(line + 15, "%llu", reinterpret_cast<unsigned long long*>(&val)) == 1)
                            maxGfxNs = std::max(maxGfxNs, val);
                    }
                }
                std::fclose(ff);
            }
            ::closedir(fdd);

            if (maxVramKiB >= 256u * 1024u && maxGfxNs > 0) {
                curGfx[pid] = maxGfxNs;
                auto it = m_prevGfx.find(pid);
                if (dtSec > 0.2 && it != m_prevGfx.end() && maxGfxNs > it->second) {
                    const double gfxMsPerSec = double(maxGfxNs - it->second) / (dtSec * 1e6);
                    if (gfxMsPerSec >= 150.0) foundGame = true;
                }
            }
        }
        ::closedir(proc);
        m_prevGfx.swap(curGfx);
        return foundGame;
    }
#endif
    std::unordered_map<int, uint64_t> m_prevGfx;
    QElapsedTimer m_clock;
    bool m_active = false;
    int m_idleStreak = 0;
};

struct SharedSettings {
    bool  initialized = false;
    qreal speed = 1.0;
    qreal cameraOrbitMinutes = 20.0;
    bool  span = false;
    qreal audioReaction = 1.0;
    StarLook look;
    std::vector<GalaxySimItem*> items;
};
SharedSettings& shared() {
    static SharedSettings s;
    return s;
}

class FrameDriver {
public:
    static FrameDriver& instance() {
        static FrameDriver d;
        return d;
    }
    void refresh() {
        int interval = 0;
        bool anyGameWatch = false;
        for (GalaxySimItem* item : shared().items) {
            if (!item->wantsFrames()) continue;
            if (item->pauseForGames()) anyGameWatch = true;
            const int ms = item->frameIntervalMs();
            interval = interval == 0 ? ms : std::min(interval, ms);
        }
        if (!anyGameWatch) {
            m_gameDetector.reset();
            m_gamePaused = false;
        }
        const SharedSettings& sh = shared();
        const bool awake = interval != 0 && !m_gamePaused;
        galaxy::AudioPulse::live().configure(sh.audioReaction > 0.0 && !sh.items.empty(), awake);
        if (interval == 0) {
            if (m_timer) m_timer->stop();
            m_running = false;
            return;
        }
        const int targetInterval = m_gamePaused ? 2000 : interval;
        if (!m_timer) {
            m_timer = new QTimer(QCoreApplication::instance());
            m_timer->setTimerType(Qt::PreciseTimer);
            QObject::connect(m_timer, &QTimer::timeout, m_timer, [this] { tick(); });
        }
        if (!m_running || m_timer->interval() != targetInterval) {
            if (!m_running) m_clock.invalidate();
            m_timer->start(targetInterval);
            m_running = true;
        }
    }

private:
    void tick() {
        const SharedSettings& sh = shared();
        bool anyGameWatch = false;
        for (GalaxySimItem* item : sh.items) {
            if (item->wantsFrames() && item->pauseForGames()) { anyGameWatch = true; break; }
        }
        if (anyGameWatch) {
            const bool pausedNow = m_gameDetector.isGameActive();
            if (pausedNow != m_gamePaused) {
                m_gamePaused = pausedNow;
                m_clock.invalidate();
                refresh();
                if (m_gamePaused) return;
            } else if (m_gamePaused) {
                return;
            }
        }
        if (m_clock.isValid()) {
            const float dt = std::min(float(m_clock.restart()) * 0.001f, 0.25f);
            galaxy::AudioPulse& pulse = galaxy::AudioPulse::live();
            pulse.update(dt);
            const float base = float(sh.speed);
            const float speed = std::min(4.f, base * (1.f + kPulsePace * float(sh.audioReaction) * pulse.level()));
            const float pace = base > 0.f ? speed / base : 1.f;
            SimEngine::sharedLive().step(dt, speed, float(sh.cameraOrbitMinutes) * pace);
        } else {
            m_clock.start();
        }
        const auto items = sh.items;
        for (GalaxySimItem* item : items) {
            if (item->wantsFrames()) item->liveFrame();
        }
    }
    QPointer<QTimer> m_timer;
    QElapsedTimer m_clock;
    GameDetector m_gameDetector;
    bool m_running = false;
    bool m_gamePaused = false;
};
} // namespace

GalaxySimItem::GalaxySimItem(QQuickItem* parent)
    : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    connect(this, &QQuickItem::visibleChanged, this, &GalaxySimItem::updateTimerState);
    updateTimerState();
    refreshCamera();
}

GalaxySimItem::~GalaxySimItem() {
    auto& items = shared().items;
    items.erase(std::remove(items.begin(), items.end(), this), items.end());
    FrameDriver::instance().refresh();
}

void GalaxySimItem::triggerUpdate() {
    update();
    emit frameUpdated();
}

bool GalaxySimItem::wantsFrames() const {
    if (m_source) return false;
    return m_running && isVisible() && m_sampleTime < 0.0 && m_speed > 0.0;
}

int GalaxySimItem::frameIntervalMs() const {
    return std::max(16, int(std::lround(1000.0 / std::max(10, m_frameRate))));
}

void GalaxySimItem::liveFrame() {
    refreshCamera();
    triggerUpdate();
}

void GalaxySimItem::setRenderLayer(int v) {
    v = std::clamp(v, 0, 3);
    if (m_renderLayer == v) return;
    m_renderLayer = v;
    emit renderLayerChanged();
    update();
}

void GalaxySimItem::setSource(GalaxySimItem* v) {
    if (v == this) v = nullptr;
    if (m_source == v) return;
    disconnect(m_sourceConn);
    m_source = v;
    if (m_source) {
        auto& items = shared().items;
        items.erase(std::remove(items.begin(), items.end(), this), items.end());
        FrameDriver::instance().refresh();
        m_sourceConn = connect(m_source, &GalaxySimItem::frameUpdated, this, &QQuickItem::update);
    }
    emit sourceChanged();
    update();
}

void GalaxySimItem::setPauseForGames(bool v) {
    if (m_pauseForGames == v) return;
    m_pauseForGames = v;
    emit pauseForGamesChanged();
    updateTimerState();
}

void GalaxySimItem::setFocusGalaxy(int v) {
    if (m_focusGalaxy == v) return;
    m_focusGalaxy = v;
    if (!m_source) activeEngine().setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
    refreshCamera();
    emit focusGalaxyChanged();
    triggerUpdate();
}

void GalaxySimItem::setFocusZoom(qreal v) {
    if (qFuzzyCompare(m_focusZoom, v)) return;
    m_focusZoom = v;
    if (!m_source) activeEngine().setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
    refreshCamera();
    emit focusGalaxyChanged();
    triggerUpdate();
}

void GalaxySimItem::componentComplete() {
    QQuickItem::componentComplete();
    if (m_source) return;
    SharedSettings& sh = shared();
    sh.items.push_back(this);
    if (!sh.initialized) {
        sh.initialized = true;
        sh.speed = m_speed;
        sh.cameraOrbitMinutes = m_cameraOrbitMinutes;
        sh.span = m_span;
        sh.audioReaction = m_audioReaction;
        sh.look = m_look;
    } else {
        adoptShared(sh.speed, sh.cameraOrbitMinutes, sh.span, sh.audioReaction, sh.look);
    }
    FrameDriver::instance().refresh();
}

void GalaxySimItem::publishShared() {
    if (m_source || !isComponentComplete()) return;
    SharedSettings& sh = shared();
    sh.initialized = true;
    sh.speed = m_speed;
    sh.cameraOrbitMinutes = m_cameraOrbitMinutes;
    sh.span = m_span;
    sh.audioReaction = m_audioReaction;
    sh.look = m_look;
    const auto items = sh.items;
    for (GalaxySimItem* item : items) {
        if (item != this) item->adoptShared(sh.speed, sh.cameraOrbitMinutes, sh.span, sh.audioReaction, sh.look);
    }
    FrameDriver::instance().refresh();
}

void GalaxySimItem::adoptShared(qreal speed, qreal cameraOrbitMinutes, bool span, qreal audioReaction,
                                const StarLook& look) {
    const bool lookDiff = m_look != look;
    m_look = look;
    const bool audioDiff = !qFuzzyCompare(m_audioReaction + 1.0, audioReaction + 1.0);
    m_audioReaction = audioReaction;
    const bool speedDiff = !qFuzzyCompare(m_speed + 1.0, speed + 1.0);
    const bool camDiff = !qFuzzyCompare(m_cameraOrbitMinutes + 1.0, cameraOrbitMinutes + 1.0);
    const bool spanDiff = m_span != span;
    m_speed = speed;
    m_cameraOrbitMinutes = cameraOrbitMinutes;
    m_span = span;
    if (speedDiff || camDiff) {
        updateTimerState();
        resampleIfFixed();
    }
    if (speedDiff) emit speedChanged();
    if (camDiff) emit cameraOrbitMinutesChanged();
    if (spanDiff) emit spanChanged();
    if (audioDiff) emit audioReactionChanged();
    if (lookDiff) emit starLookChanged();
    triggerUpdate();
}

void GalaxySimItem::setLook(StarLook look) {
    if (look == m_look) return;
    m_look = look;
    emit starLookChanged();
    publishShared();
    triggerUpdate();
}

void GalaxySimItem::setSoftDiscStars(qreal v) {
    StarLook l = m_look;
    l.softDiscs = std::clamp(v, 0.0, 1.0);
    setLook(l);
}

void GalaxySimItem::setGasGlow(qreal v) {
    StarLook l = m_look;
    l.gas = std::clamp(v, 0.0, 2.0);
    setLook(l);
}

void GalaxySimItem::setStarCount(qreal v) {
    StarLook l = m_look;
    l.count = std::clamp(v, 0.25, 10.0);
    setLook(l);
}

void GalaxySimItem::setBrightStars(qreal v) {
    StarLook l = m_look;
    l.bright = std::clamp(v, 0.0, 0.5);
    setLook(l);
}

void GalaxySimItem::resampleIfFixed() {
    if (m_source || m_sampleTime < 0.0) return;
    m_localSim = std::make_unique<SimEngine>();
    m_localSim->setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
    m_localSim->advanceToTime(double(m_sampleTime), float(m_speed), float(m_cameraOrbitMinutes));
    refreshCamera();
}

void GalaxySimItem::setAudioReaction(qreal v) {
    v = std::clamp(v, 0.0, 2.0);
    if (qFuzzyCompare(m_audioReaction + 1.0, v + 1.0)) return;
    m_audioReaction = v;
    emit audioReactionChanged();
    publishShared();
    triggerUpdate();
}

void GalaxySimItem::setWindows(const QVariantList& v) {
    if (v == m_windowList) return;
    m_windowList = v;
    m_windows = nebula::parse(v);
    m_windowsDirty = true;
    emit windowsChanged();
    if (m_windowNebula > 0.0 && m_running) triggerUpdate();
}

void GalaxySimItem::setWindowNebula(qreal v) {
    v = std::clamp(v, 0.0, 2.0);
    if (qFuzzyCompare(m_windowNebula + 1.0, v + 1.0)) return;
    m_windowNebula = v;
    m_windowsDirty = true;
    emit windowNebulaChanged();
    triggerUpdate();
}

void GalaxySimItem::setAudioTestBpm(qreal v) {
    v = std::max(0.0, v);
    if (qFuzzyCompare(m_audioTestBpm + 1.0, v + 1.0)) return;
    m_audioTestBpm = v;
    syncLocalPulse();
    emit audioTestBpmChanged();
    triggerUpdate();
}

void GalaxySimItem::syncLocalPulse() {
    if (m_source || m_sampleTime < 0.0 || m_audioTestBpm <= 0.0) {
        m_localPulse.reset();
        return;
    }
    if (!m_localPulse) m_localPulse = std::make_unique<galaxy::AudioPulse>();
    m_localPulse->synthesize(double(m_sampleTime), double(m_audioTestBpm));
}

QString GalaxySimItem::audioState() const {
    return QStringLiteral("audio reaction %1, %2")
        .arg(m_audioReaction)
        .arg(QString::fromStdString(galaxy::AudioPulse::live().describe()));
}

void GalaxySimItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    triggerUpdate();
}

void GalaxySimItem::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange) {
        disconnect(m_animatingConnection);
        if (data.window && !m_source)
            m_animatingConnection = connect(data.window, &QQuickWindow::afterAnimating, this, &GalaxySimItem::checkDeviceScale);
    } else if (change == ItemDevicePixelRatioHasChanged) {
        triggerUpdate();
    }
}

void GalaxySimItem::checkDeviceScale() {
    const QPointF o = mapToScene(QPointF(0.0, 0.0));
    const QPointF s(QLineF(o, mapToScene(QPointF(1.0, 0.0))).length(), QLineF(o, mapToScene(QPointF(0.0, 1.0))).length());
    if (s == m_deviceScale) return;
    m_deviceScale = s;
    triggerUpdate();
}

void GalaxySimItem::setSpeed(qreal v) {
    v = std::clamp(v, 0.0, 4.0);
    if (qFuzzyCompare(m_speed + 1.0, v + 1.0)) return;
    m_speed = v;
    updateTimerState();
    resampleIfFixed();
    emit speedChanged();
    publishShared();
    triggerUpdate();
}

void GalaxySimItem::setSpan(bool v) {
    if (m_span == v) return;
    m_span = v;
    emit spanChanged();
    publishShared();
}

void GalaxySimItem::setCanvas(const QRectF& v) {
    if (m_canvas == v) return;
    m_canvas = v;
    emit canvasChanged();
    triggerUpdate();
}

void GalaxySimItem::refreshCamera() {
    if (m_source) return;
    m_camera = activeEngine().camera();
    emit cameraChanged();
}

QMatrix4x4 GalaxySimItem::cameraBasis() const {
    const CameraPose& c = m_source ? m_source->m_camera : m_camera;
    return QMatrix4x4(c.right.x, c.down.x, c.back.x, 0.f,
                      c.right.y, c.down.y, c.back.y, 0.f,
                      c.right.z, c.down.z, c.back.z, 0.f,
                      0.f,       0.f,      0.f,      1.f);
}

qreal GalaxySimItem::focalLength() const {
    const CameraPose& c = m_source ? m_source->m_camera : m_camera;
    return qreal(c.distance * c.zoom);
}

void GalaxySimItem::setCameraOrbitMinutes(qreal v) {
    v = std::clamp(v, 0.0, 600.0);
    if (qFuzzyCompare(m_cameraOrbitMinutes + 1.0, v + 1.0)) return;
    m_cameraOrbitMinutes = v;
    resampleIfFixed();
    emit cameraOrbitMinutesChanged();
    publishShared();
    triggerUpdate();
}

void GalaxySimItem::setRunning(bool v) {
    if (m_running == v) return;
    m_running = v;
    updateTimerState();
    if (m_running && m_windowsDirty) triggerUpdate();
    emit runningChanged();
}

void GalaxySimItem::setPulseSeconds(qreal v) {
    if (qFuzzyCompare(m_pulseSeconds, v)) return;
    m_pulseSeconds = v;
    emit pulseSecondsChanged();
    triggerUpdate();
}

void GalaxySimItem::setDustStrength(qreal v) {
    if (qFuzzyCompare(m_dustStrength, v)) return;
    m_dustStrength = v;
    emit dustStrengthChanged();
    triggerUpdate();
}

void GalaxySimItem::setBrightness(qreal v) {
    if (qFuzzyCompare(m_brightness, v)) return;
    m_brightness = v;
    emit brightnessChanged();
    triggerUpdate();
}

void GalaxySimItem::setFrameRate(int v) {
    v = std::clamp(v, 10, 120);
    if (m_frameRate == v) return;
    m_frameRate = v;
    updateTimerState();
    emit frameRateChanged();
}

void GalaxySimItem::setSampleTime(qreal v) {
    if (qFuzzyCompare(m_sampleTime, v)) return;
    m_sampleTime = v;
    updateTimerState();
    if (!m_source && m_sampleTime >= 0.0) {
        if (!m_localSim) m_localSim = std::make_unique<SimEngine>();
        m_localSim->setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
        m_localSim->advanceToTime(double(m_sampleTime), float(m_speed), float(m_cameraOrbitMinutes));
    }
    syncLocalPulse();
    refreshCamera();
    emit sampleTimeChanged();
    triggerUpdate();
}

void GalaxySimItem::updateTimerState() {
    if (!m_source) FrameDriver::instance().refresh();
}

SimEngine& GalaxySimItem::activeEngine() {
    if (m_source) return m_source->activeEngine();
    if (m_sampleTime >= 0.0) {
        if (!m_localSim) m_localSim = std::make_unique<SimEngine>();
        return *m_localSim;
    }
    return SimEngine::sharedLive();
}

namespace {
inline bool isVolumetric(uint8_t k) {
    return k == KindGoldDust || k == KindGreyDust || k == KindRedCloud || k == KindCoreGlow || k == KindSatCloud;
}

struct Sprite {
    float sx, sy;
    float size;
    float r, g, b, a;
    float sharp, absorb;
    float dirX, dirY, stretch;
    uint8_t kind;
};

constexpr float kRefPx = 2160.f;
constexpr float kPile = 1.5f, kCeiling = 0.45f, kTopCeiling = 0.85f, kTopShare = 0.04f, kTopBoost = 2.f;
constexpr float kChroma = 0.75f, kAccentShare = 0.08f;
constexpr float kCompShare = 0.15f, kCompDisc = 6.f;
constexpr float kGrainDensity = 0.5f, kGrainMax = 0.12f, kGrainShare = 0.8f;
constexpr float kGrainFaint = 0.14f, kGrainRel = 0.5f, kGrainRange = 24.f;
constexpr float kHeadroom = 1.3f;
constexpr float kDustShade = 0.35f;
inline float kPileNorm() {
    static const float n = (1.f - 1.f / kGrainRange) / std::log(kGrainRange);
    return n;
}
constexpr float kKnotComp = 0.6f;
constexpr float kLightSmooth = 0.4f;
constexpr int kSoftExtra = 8;
constexpr float kSoftLin = 0.401f, kSoftFloor = 4e-4f, kSoftFade = 0.3f, kSoftSpread = 3.5f, kSoftNear = 8.f, kSoftFar = 24.f;

inline float shownLight(float light, uint8_t ceiling) {
    const float c = std::max(float(ceiling) / 255.f, 1e-3f), x = light / c, x2 = x * x;
    return c * x / std::sqrt(std::sqrt(1.f + x2 * x2));
}
inline float softWeight(float shown) {
    if (shown <= 0.25f * kSoftFloor) return 0.f;
    return smoothstep(0.25f * kSoftFloor, kSoftFloor, shown) * (1.f - smoothstep((1.f - kSoftFade) * kSoftLin, kSoftLin, shown));
}

// Per-ceiling light thresholds so softWeight avoids sqrt(sqrt(...)) on ~90% of stars.
struct SoftGate { float lo[256], loFull[256], hiFade[256], hi[256]; };
float invShownLight(float target, uint8_t c) {
    const float cf = std::max(float(c) / 255.f, 1e-3f);
    if (target >= cf) return 1e30f;
    float a = 0.f, b = 1e6f;
    for (int it = 0; it < 64; ++it) {
        const float m = 0.5f * (a + b);
        if (shownLight(m, c) < target) a = m; else b = m;
    }
    return b;
}
const SoftGate& softGate() {
    static const SoftGate g = [] {
        SoftGate t{};
        for (int c = 0; c < 256; ++c) {
            t.lo[c]     = invShownLight(0.25f * kSoftFloor, uint8_t(c));
            t.loFull[c] = invShownLight(kSoftFloor, uint8_t(c));
            t.hiFade[c] = invShownLight((1.f - kSoftFade) * kSoftLin, uint8_t(c));
            t.hi[c]     = invShownLight(kSoftLin, uint8_t(c));
        }
        return t;
    }();
    return g;
}
inline float softWeightFast(float light, uint8_t c) {
    const SoftGate& g = softGate();
    if (light <= g.lo[c] || light >= g.hi[c]) return 0.f;
    if (light >= g.loFull[c] && light <= g.hiFade[c]) return 1.f;
    return softWeight(shownLight(light, c));
}

inline bool isKnot(const SimParticle& p) { return p.kind == KindSatStar && p.sharpness < 8.f; }

struct GasStyle { float density, chroma, orbit, across, glow; };
const GasStyle* gasStyle(uint8_t kind) {
    static constexpr GasStyle disc{1.f, 0.85f, 1.4f, 1.f, 1.f}, sat{1.f, 1.f, 1.4f, 1.f, 1.f},
                              plume{0.35f, 0.7f, 0.f, 1.f, 1.f}, jet{1.f, 0.6f, 0.f, 0.3f, 0.65f};
    switch (kind) {
    case KindGoldDust: case KindGreyDust: return &disc;
    case KindSatCloud: return &sat;
    case KindRedCloud: return &plume;
    case KindGoldJet: return &jet;
    default: return nullptr;
    }
}

inline uint32_t mixBits(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float starColour(float r, float g, float b, float chroma, uint8_t ceiling, uint8_t* out) {
    const float y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    r = std::max(0.f, y + (r - y) * chroma);
    g = std::max(0.f, y + (g - y) * chroma);
    b = std::max(0.f, y + (b - y) * chroma);
    const float m = std::max(std::max(r, g), std::max(b, 1e-4f)), k = 255.f / m;
    out[0] = uint8_t(std::min(r * k + 0.5f, 255.f));
    out[1] = uint8_t(std::min(g * k + 0.5f, 255.f));
    out[2] = uint8_t(std::min(b * k + 0.5f, 255.f));
    out[3] = ceiling;
    return m;
}

struct DiscLight {
    static constexpr int kN = 32;
    float sharp = -1.f;
    float disp[2 * kN + 2] = {}, lin[2 * kN + 2] = {};
    float at(const float* t, float a) const {
        const float f = clampf(a, 0.f, 2.f) * float(kN);
        const int i = int(f);
        return t[i] + (t[i + 1] - t[i]) * (f - float(i));
    }
    float light(float a) const { return at(disp, a); }
    float linear(float a) const { return at(lin, a); }
};
const DiscLight& discLight(float sharp) {
    static DiscLight cache[16];
    static int last = 0, next = 0;
    if (cache[last].sharp == sharp) return cache[last];
    for (int i = 0; i < 16; ++i)
        if (cache[i].sharp == sharp) return cache[last = i];
    DiscLight& d = cache[last = next];
    next = (next + 1) % 16;
    d = DiscLight();
    d.sharp = sharp;
    const float w = smoothstep(4.2f, 8.5f, sharp);
    constexpr int kSteps = 128;
    for (int k = 0; k < kSteps; ++k) {
        const float r = (float(k) + 0.5f) / float(kSteps), r2 = r * r;
        const float halo = std::exp(-3.f * r2);
        const float kernel = (halo + (0.85f * std::exp(-sharp * r2) + 0.15f * halo - halo) * w)
                           * (1.f - smoothstep(0.68f, 1.f, r2));
        for (int j = 0; j < 2 * DiscLight::kN + 2; ++j) {
            const float v = std::min(kernel * float(j) / float(DiscLight::kN), 1.f);
            d.disp[j] += v * r;
            d.lin[j] += std::pow(v, 2.2f) * r;
        }
    }
    for (int j = 0; j < 2 * DiscLight::kN + 2; ++j) {
        d.disp[j] *= kTau / float(kSteps);
        d.lin[j] *= kTau / float(kSteps);
    }
    return d;
}

struct StarTables {
    float radius[256], dirX[256], dirY[256], light[256], comp[256];
    StarTables() {
        for (int k = 0; k < 256; ++k) {
            const float u = (float(k) + 0.5f) / 256.f;
            radius[k] = std::sqrt(-std::log(1.f - u * (1.f - std::exp(-3.f))) / 3.f);
            dirX[k] = std::cos(kTau * u);
            dirY[k] = std::sin(kTau * u);
            light[k] = 1.f / (1.f - u * (1.f - 1.f / kGrainRange));
            comp[k] = std::pow(0.3f + 0.5f * u, 2.2f);
        }
    }
};
const StarTables& starTables() {
    static const StarTables t;
    return t;
}

struct PileLook { float perLight, faint, share, pile; uint8_t ceiling, top; };
const PileLook& pileLook(float L) {
    static const auto table = [] {
        std::array<PileLook, 257> t{};
        const StarTables& st = starTables();
        for (int k = 0; k <= 256; ++k) {
            const float l = std::max(float(k) / 256.f, 1e-3f), pile = std::pow(l, 2.2f);
            const float faint = std::max(kGrainFaint, kGrainRel * l);
            float added = 0.f;
            for (float q : st.light) added += std::pow(std::min(l + faint * std::pow(q, 1.f / 2.2f), 1.f), 2.2f) - pile;
            added /= 256.f;
            const float n = std::min(std::min(kGrainDensity * l, kGrainMax), kGrainShare * pile / std::max(added, 1e-6f));
            const float room = std::max(kHeadroom - l, 0.35f);
            t[k] = { n / l, std::pow(faint, 2.2f), n * added / pile, kPile * std::pow(l, 1.2f),
                     uint8_t(255.f * std::min(kCeiling, std::pow(room, 2.2f)) + 0.5f),
                     uint8_t(255.f * std::min(kTopCeiling, std::pow(room + 0.1f, 2.2f)) + 0.5f) };
        }
        return t;
    }();
    return table[std::min(256, int(std::max(L, 0.f) * 256.f + 0.5f))];
}

struct LightGrid {
    static constexpr float kInvCell = 72.f;
    int nx = 0, ny = 0;
    float halfW = 0.f, halfH = 0.f;
    std::vector<float> light, dust, tmp, wx;

    void cover(float hw, float hh) {
        nx = int(std::ceil(2.f * hw * kInvCell)) + 2;
        ny = int(std::ceil(2.f * hh * kInvCell)) + 2;
        halfW = 0.5f * float(nx) / kInvCell;
        halfH = 0.5f * float(ny) / kInvCell;
        light.assign(size_t(nx) * ny, 0.f);
        dust.assign(size_t(nx) * ny, 0.f);
    }
    void clear() {
        std::fill(light.begin(), light.end(), 0.f);
        std::fill(dust.begin(), dust.end(), 0.f);
    }
    void splat(std::vector<float>& map, float sx, float sy, float r, float l) {
        const float gr = r * kInvCell;
        const float gx = (sx + halfW) * kInvCell - 0.5f, gy = (sy + halfH) * kInvCell - 0.5f;
        l *= kInvCell * kInvCell;
        if (gr <= 1.5f) {
            if (!(gx >= 0.f && gy >= 0.f)) return;
            const int x0 = int(gx), y0 = int(gy);
            if (x0 + 1 >= nx || y0 + 1 >= ny) return;
            const float fx = gx - float(x0), fy = gy - float(y0);
            float* c = &map[size_t(y0) * nx + x0];
            c[0] += l * (1.f - fx) * (1.f - fy);
            c[1] += l * fx * (1.f - fy);
            c[nx] += l * (1.f - fx) * fy;
            c[nx + 1] += l * fx * fy;
            return;
        }
        const int x0 = std::max(0, int(std::ceil(gx - gr))), x1 = std::min(nx - 1, int(std::floor(gx + gr)));
        const int y0 = std::max(0, int(std::ceil(gy - gr))), y1 = std::min(ny - 1, int(std::floor(gy + gr)));
        if (x0 > x1 || y0 > y1) return;
        const float k = 1.f / (gr * gr), norm = 15.f / (16.f * gr);
        wx.resize(size_t(x1 - x0 + 1));
        for (int x = x0; x <= x1; ++x) {
            const float w = std::max(0.f, 1.f - k * (float(x) - gx) * (float(x) - gx));
            wx[x - x0] = w * w;
        }
        for (int y = y0; y <= y1; ++y) {
            const float w = std::max(0.f, 1.f - k * (float(y) - gy) * (float(y) - gy));
            const float ly = l * norm * norm * w * w;
            float* row = &map[size_t(y) * nx];
            for (int x = x0; x <= x1; ++x) row[x] += ly * wx[x - x0];
        }
    }
    void soften(std::vector<float>& map) {
        tmp.resize(map.size());
        for (int y = 0; y < ny; ++y) {
            const float* a = &map[size_t(y) * nx];
            float* b = &tmp[size_t(y) * nx];
            for (int x = 0; x < nx; ++x)
                b[x] = 0.25f * (a[std::max(x - 1, 0)] + 2.f * a[x] + a[std::min(x + 1, nx - 1)]);
        }
        for (int y = 0; y < ny; ++y) {
            const float* up = &tmp[size_t(std::max(y - 1, 0)) * nx];
            const float* mid = &tmp[size_t(y) * nx];
            const float* down = &tmp[size_t(std::min(y + 1, ny - 1)) * nx];
            float* out = &map[size_t(y) * nx];
            for (int x = 0; x < nx; ++x) out[x] = 0.25f * (up[x] + 2.f * mid[x] + down[x]);
        }
    }
    float sample(const std::vector<float>& map, float sx, float sy) const {
        const float gx = clampf((sx + halfW) * kInvCell - 0.5f, 0.f, float(nx) - 1.001f);
        const float gy = clampf((sy + halfH) * kInvCell - 0.5f, 0.f, float(ny) - 1.001f);
        const int x0 = int(gx), y0 = int(gy);
        const float fx = gx - float(x0), fy = gy - float(y0);
        const float* c = &map[size_t(y0) * nx + x0];
        return (c[0] * (1.f - fx) + c[1] * fx) * (1.f - fy) + (c[nx] * (1.f - fx) + c[nx + 1] * fx) * fy;
    }
};

struct MapHistory {
    struct Key {
        uint64_t engine = 0;
        float bright = 0.f, dustAmp = 0.f, pulsePeriod = 0.f;
        bool portrait = false;
        int focus = -1, nx = 0, ny = 0;
        bool operator==(const Key& o) const {
            return engine == o.engine && bright == o.bright && dustAmp == o.dustAmp && pulsePeriod == o.pulsePeriod
                && portrait == o.portrait && focus == o.focus && nx == o.nx && ny == o.ny;
        }
    };
    struct Slot {
        Key key;
        bool used = false;
        uint64_t stamp = 0;
        double baseTime = -1.0, lastTime = -1.0;
        std::vector<float> baseLight, baseDust;
        std::vector<float> lastLight, lastDust;
    };
    Slot entries[4];
    uint64_t clock = 0;

    void apply(const Key& key, double t, std::vector<float>& light, std::vector<float>& dust) {
        Slot* s = nullptr;
        for (Slot& x : entries)
            if (x.used && x.key == key) s = &x;
        if (!s) {
            s = &entries[0];
            for (Slot& x : entries)
                if (!x.used || x.stamp < s->stamp) s = &x;
            *s = Slot();
            s->key = key;
            s->used = true;
        }
        s->stamp = ++clock;
        if (t != s->lastTime) {
            if (t - s->lastTime > 0.0 && t - s->lastTime < 1.0) {
                s->baseLight.swap(s->lastLight);
                s->baseDust.swap(s->lastDust);
                s->baseTime = s->lastTime;
            } else {
                s->baseLight.clear();
                s->baseDust.clear();
            }
            s->lastTime = t;
        }
        const double dt = t - s->baseTime;
        if (!s->baseLight.empty() && dt > 0.0 && dt < 1.0) {
            const float blend = float(1.0 - std::exp(-dt / double(kLightSmooth)));
            for (size_t k = 0; k < light.size(); ++k) {
                light[k] = s->baseLight[k] + (light[k] - s->baseLight[k]) * blend;
                dust[k] = s->baseDust[k] + (dust[k] - s->baseDust[k]) * blend;
            }
        }
        s->lastLight = light;
        s->lastDust = dust;
    }
};

struct PixelStar {
    float sx, sy;
    float light;
    float pile;
    uint8_t rgba[4];
    uint32_t seed;
    float comps;
    float near, far;
    bool knot;
    bool top;
    bool lift;
    float spread;
    float soft;
};

// "Bright stars": the default kTopShare of picks get kTopBoost as always; stars
// picked past it are lifted to kBrightLift of their (near-white) ceiling, so a
// larger share reads as more bright stars. The rest stay as they are.
constexpr float kBrightLift = 0.8f;

PixelStar pixelStar(int i, Sprite& sp, const DiscLight& dl, bool knot, float bright) {
    const uint32_t h = mixBits(uint32_t(i) * 0x9e3779b9u + 0x632be5abu);
    const float rpx = std::max(sp.size * kRefPx, 1.8f), area = rpx * rpx * sp.stretch;
    const float pick = float(h & 1023u) / 1024.f;
    const bool picked = pick < bright;
    const bool top = picked || rpx > kCompDisc;
    const bool accent = knot || float(h >> 10 & 1023u) / 1024.f < kAccentShare;
    const float share = starTables().light[h >> 20 & 255u] * kPileNorm();
    const float boost = picked ? kTopBoost : 1.f;
    PixelStar st{ sp.sx, sp.sy, dl.linear(sp.a) * area * boost, share * dl.light(sp.a) * area * boost,
                  {}, h, 0.f, 2.f, 5.f, knot, top, picked && pick >= kTopShare && !knot, kSoftSpread * rpx, 0.f };
    starColour(sp.r, sp.g, sp.b, accent ? 1.f : kChroma, 0, st.rgba);
    const float m = clampf(std::max(std::max(sp.r, sp.g), sp.b), 0.f, 1.f);
    const float dim = m * m * std::sqrt(std::sqrt(m));
    st.light *= dim;
    st.pile *= dim;
    if (knot) {
        st.comps = float(4 + (h >> 28 & 3u));
        st.near = 2.f;
        st.far = 3.2f;
        sp.size *= 0.35f;
        sp.a *= 0.3f;
    } else if (rpx > kCompDisc) {
        st.comps = std::min(3.f, std::floor(1.f + (rpx - kCompDisc) / 3.f));
    } else if (float(h >> 28) / 16.f < kCompShare) {
        st.comps = 1.f;
    }
    return st;
}

struct GrainCloud {
    float sx, sy;
    float ax, ay, bx, by;
    float count;
    float light;
    uint8_t rgba[4];
    uint32_t seed;
    uint8_t top;
};

struct SpriteCache {
    bool valid = false;
    uint64_t engineId = 0, serial = 0;
    CameraPose cam;
    float pulsePeriod = 0.f, dustAmp = 0.f, bright = 0.f;
    bool portrait = false;
    StarLook look;
    const galaxy::AudioPulse* pulse = nullptr;
    uint64_t pulseSerial = 0;
    float audio = 0.f;
    std::vector<Sprite> sprites;
    std::vector<int> cloudOrder;
    std::vector<int> starOrder;
    std::vector<std::pair<float, int>> scratch;
    std::vector<int> grainIdx;
    std::vector<PixelStar> pixelStars;
    std::vector<GrainCloud> grainClouds;
    LightGrid grid;
    float gridW = 0.f, gridH = 0.f;
    MapHistory history;
};
SpriteCache& spriteCache() {
    static SpriteCache c;
    return c;
}
inline bool samePose(const CameraPose& a, const CameraPose& b) {
    return std::memcmp(&a, &b, sizeof(CameraPose)) == 0;
}

void buildSprites(SpriteCache& c, const SimEngine& sim, const CameraPose& cam,
                  float pulsePeriod, float dustAmp, float bright, bool portrait,
                  const galaxy::AudioPulse* pulse, float audio, const StarLook& opt) {
    const auto& pts = sim.particles();
    const GalaxyBody& gold = sim.galaxy(0);
    const GalaxyBody& grey = sim.galaxy(1);
    const float camZoom = cam.zoom;
    const float zCam = cam.distance;
    const float pulsePhase = float(std::fmod(sim.animTime() / double(pulsePeriod), 1000.0)) * kTau;
    const int focus = sim.focusGalaxy();

    constexpr int kProfile = galaxy::AudioPulse::kProfile;
    float waveLevel[kGalaxies][kProfile];
    float waveLift[kGalaxies][kProfile];
    float waveMean[kGalaxies];
    float waveScale[kGalaxies];
    if (pulse) {
        for (int g = 0; g < kGalaxies; ++g) {
            const float radius = sim.galaxy(g).discRadius;
            waveMean[g] = pulse->profile(g, waveLevel[g], waveLift[g]) * audio;
            waveScale[g] = float(kProfile - 1) / (galaxy::AudioPulse::kReach * radius);
            for (int k = 0; k < kProfile; ++k) {
                waveLevel[g][k] *= audio;
                waveLift[g][k] *= audio * kPulseLift * radius;
            }
        }
    }

    c.sprites.resize(pts.size());
    c.cloudOrder.clear();
    c.starOrder.clear();
    c.scratch.clear();
    c.grainIdx.clear();
    c.pixelStars.clear();
    c.grainClouds.clear();
    LightGrid& grid = c.grid;
    if (grid.nx == 0 || grid.halfW < c.gridW || grid.halfH < c.gridH) grid.cover(c.gridW, c.gridH);
    else grid.clear();

    const float shimmerBase = pulsePhase * 1.4f;
    const float softDiscs = float(opt.softDiscs), gasGlow = float(opt.gas), brightShare = float(opt.bright);
    for (int i = 0; i < int(pts.size()); ++i) {
        const SimParticle& p = pts[i];
        if (focus >= 0 && p.home != focus) {
            c.sprites[i].a = 0.f;
            continue;
        }
        Vec3 pos = p.pos;
        float beat = 0.f;
        if (pulse) {
            const GalaxyBody& home = sim.galaxy(p.home);
            const Vec3 d = sub3(p.pos, home.pos);
            const float f = len3(d) * waveScale[p.home];
            if (f < float(kProfile - 1)) {
                const int k = int(f);
                const float t = f - float(k);
                beat = waveLevel[p.home][k] + (waveLevel[p.home][k + 1] - waveLevel[p.home][k]) * t;
                const float up = waveLift[p.home][k] + (waveLift[p.home][k + 1] - waveLift[p.home][k]) * t;
                const float swell = kPulseSwell * beat;
                pos = {p.pos.x + d.x * swell + home.normal.x * up,
                       p.pos.y + d.y * swell + home.normal.y * up,
                       p.pos.z + d.z * swell + home.normal.z * up};
            }
        }

        Vec3 rel = sub3(pos, cam.target);
        float depth = dot3(rel, cam.back);
        float eyeDist = zCam - depth;
        float persp = zCam / std::max(0.16f * zCam, eyeDist);
        float nearFade = smoothstep(0.20f * zCam, 0.42f * zCam, eyeDist);

        float sx = dot3(rel, cam.right) * persp * camZoom;
        float sy = dot3(rel, cam.down) * persp * camZoom;
        if (portrait) {
            float tmp = sx;
            sx = -sy;
            sy = tmp;
        }

        float r = p.r, g = p.g, b = p.b;
        float alpha = p.baseAlpha;
        float stretch = 1.f;
        float dirX = 0.f, dirY = 1.f;
        float sharp = p.sharpness;
        float absorb = p.absorb;

        if (p.kind == KindCoreGlow) {
            float pMod = 1.f + dustAmp * 0.45f * fastSin(pulsePhase + p.seed * 1.2f);
            alpha *= pMod * bright;
        } else if (p.kind == KindGoldJet) {
            float ageFrac = clampf(p.age / std::max(0.05f, p.maxAge), 0.f, 1.f);
            float dGold = len3(sub3(p.pos, gold.pos));
            float fade = smoothstep(0.f, 0.05f, ageFrac) * (1.f - smoothstep(0.50f, 1.f, ageFrac));
            float distFade = std::exp(-7.5f * dGold);
            alpha *= fade * distFade * bright;

            float vx = dot3(p.vel, cam.right), vy = dot3(p.vel, cam.down);
            if (portrait) { float t = vx; vx = -vy; vy = t; }
            float vl = std::sqrt(vx * vx + vy * vy);
            if (vl > 1e-4f) { dirX = vx / vl; dirY = vy / vl; }
            stretch = (sharp < 5.f) ? 2.8f : 1.9f;

            float tCol = smoothstep(0.03f, 0.28f, dGold);
            r = 1.0f;
            g = 0.90f * (1.f - tCol) + 0.50f * tCol;
            b = 0.62f * (1.f - tCol) + 0.12f * tCol;
        } else if (p.kind == KindRedStar || p.kind == KindRedCloud) {
            float dGrey = len3(sub3(p.pos, grey.pos));
            float dGold = len3(sub3(p.pos, gold.pos));
            float captured = smoothstep(0.42f, 0.22f, p.minGoldDist) * smoothstep(0.54f, 0.28f, dGold);
            float effMax = captured > 0.35f ? (p.maxAge * 2.2f) : p.maxAge;
            float ageFrac = clampf(p.age / std::max(0.1f, effMax), 0.f, 1.f);

            float emerge = smoothstep(0.f, 0.07f, ageFrac) * smoothstep(0.015f, 0.055f, dGrey);
            float escapeDim = std::exp(-2.55f * dGrey) * (1.f - smoothstep(0.56f, 1.0f, ageFrac));
            float captureDim = (1.f - smoothstep(0.76f, 1.0f, ageFrac)) * 0.92f;
            float dim = escapeDim * (1.f - captured) + std::max(escapeDim, captureDim) * captured;
            alpha *= emerge * dim * bright;

            float cool = clampf(dGrey * 1.65f + ageFrac * 0.45f, 0.f, 1.f);
            float c1 = smoothstep(0.02f, 0.28f, cool);
            float c2 = smoothstep(0.28f, 0.85f, cool);
            r = 1.00f * (1.f - c2) + 0.55f * c2;
            g = (0.72f * (1.f - c1) + 0.22f * c1) * (1.f - c2) + 0.04f * c2;
            b = (0.42f * (1.f - c1) + 0.09f * c1) * (1.f - c2) + 0.06f * c2;
            r = r * (1.f - 0.55f * captured) + 1.00f * (0.55f * captured);
            g = g * (1.f - 0.55f * captured) + 0.26f * (0.55f * captured);
            b = b * (1.f - 0.55f * captured) + 0.14f * (0.55f * captured);
            if (p.kind == KindRedStar && p.seed > 0.955f && dGrey < 0.24f) {
                r = 0.82f; g = 0.90f; b = 1.00f;
            }

            float vx = dot3(p.vel, cam.right), vy = dot3(p.vel, cam.down);
            if (portrait) { float t = vx; vx = -vy; vy = t; }
            float vl = std::sqrt(vx * vx + vy * vy);
            if (vl > 1e-4f) { dirX = vx / vl; dirY = vy / vl; }
            stretch = (p.kind == KindRedCloud) ? (1.85f + 0.8f * p.seed) : (1.18f - 0.18f * captured);
        } else {
            const bool sat = (p.kind == KindSatStar || p.kind == KindSatCloud);
            float ageFrac = clampf(p.age / std::max(sat ? 0.05f : 0.5f, p.maxAge), 0.f, 1.f);
            float fade = smoothstep(0.f, p.fadeIn, ageFrac) * (1.f - smoothstep(p.fadeOut, 1.f, ageFrac));
            bool isDust = (p.kind == KindGoldDust || p.kind == KindGreyDust || p.kind == KindSatCloud);
            if (isDust) {
                float pMod = 1.f + dustAmp * fastSin(pulsePhase + p.seed * kTau);
                if (absorb > 0.1f) {
                    float coreClear;
                    if (sat) {
                        const GalaxyBody& home = sim.galaxy(p.home);
                        coreClear = smoothstep(0.10f * home.discRadius, 0.30f * home.discRadius, len3(sub3(p.pos, home.pos)));
                    } else {
                        float dCore = std::min(len3(sub3(p.pos, gold.pos)), len3(sub3(p.pos, grey.pos)));
                        coreClear = smoothstep(0.03f, 0.095f, dCore);
                    }
                    alpha *= fade * coreClear;
                } else {
                    alpha *= fade * pMod * bright;
                }
            } else {
                float shimmer = 0.86f + 0.14f * fastSin(shimmerBase + p.seed * 47.3f);
                alpha *= fade * shimmer * bright;
            }
            if (p.lobe == kLobeDebris) {
                const GalaxyBody& home = sim.galaxy(p.home);
                alpha *= smoothstep(0.2f * home.discRadius, 0.75f * home.discRadius, len3(sub3(p.pos, home.pos)));
            }
        }

        float size = p.size;
        if (pulse) {
            if (p.kind == KindCoreGlow) {
                alpha *= 1.f + kPulseGlowFlare * waveMean[p.home];
                size *= 1.f + kPulseGlowSwell * waveMean[p.home];
            } else if (absorb <= 0.1f) {
                alpha *= 1.f + kPulseGlint * beat;
            }
        }

        alpha *= nearFade;

        const float rs = size * persp * camZoom;
        c.sprites[i] = { sx, sy, rs, r, g, b, alpha, sharp, absorb, dirX, dirY, stretch, p.kind };
        const bool star = sharp > 6.f && absorb <= 0.1f;
        const bool knot = star && isKnot(p);
        // "Soft glowing stars": a steady random share of star particles keeps its old
        // soft disc (drawn with the clouds' sprites) instead of becoming pixel stars.
        const bool disc = star && !knot && softDiscs > 0.f
                       && float(mixBits(uint32_t(i) * 0xcc9e2d51u + 0x7f4a7c15u) & 0xFFFFu) * (1.f / 65536.f) < softDiscs;
        if (alpha > 0.0005f) {
            const DiscLight& dl = discLight(sharp);
            const float l = dl.light(alpha) * rs * rs * stretch;
            grid.splat(absorb > 0.1f ? grid.dust : grid.light, sx, sy, stretch == 1.f ? rs : rs * std::sqrt(stretch),
                       absorb > 0.1f ? l * absorb : l);
            if (star) {
                if (!disc) c.pixelStars.push_back(pixelStar(i, c.sprites[i], dl, knot, brightShare));
            } else if (absorb <= 0.1f && gasStyle(p.kind)) {
                c.grainIdx.push_back(i);
            }
        }
        if (star && !knot && !disc) continue;
        if (isVolumetric(p.kind)) c.scratch.emplace_back(depth, i);
        else c.starOrder.push_back(i);
    }

    grid.soften(grid.light);
    grid.soften(grid.dust);
    if (&sim == &SimEngine::sharedLive()) {
        const MapHistory::Key key{ sim.id(), bright, dustAmp, pulsePeriod, portrait, focus, grid.nx, grid.ny };
        c.history.apply(key, sim.animTime(), grid.light, grid.dust);
    }
    for (size_t k = 0; k < grid.light.size(); ++k) {
        const float x = kDustShade * grid.dust[k];
        grid.dust[k] = 1.f / (1.f + x + 0.5f * x * x);
        grid.light[k] = std::min(grid.light[k] * grid.dust[k], 1.f);
    }

    c.grainClouds.reserve(c.grainIdx.size());
    for (PixelStar& st : c.pixelStars) {
        const float L = grid.sample(grid.light, st.sx, st.sy);
        const PileLook& look = pileLook(L);
        st.light += look.pile * st.pile;
        st.spread = std::max(st.spread, kSoftFar + (kSoftNear - kSoftFar) * smoothstep(0.02f, 0.25f, L));
        st.rgba[3] = st.top ? look.top : look.ceiling;
        st.soft = st.knot ? 0.f : 1.f - smoothstep((1.f - kSoftFade) * kCeiling, kCeiling, st.light);
        if (!st.knot && st.light > kCeiling) {
            st.knot = true;
            st.comps = std::min(4.f, (st.light - kCeiling) / kCeiling);
            st.near = 2.f;
            st.far = 3.5f;
        }
        // Lifted stars stay single stars (no knot); the lift is applied when drawn.
        if (st.knot) st.lift = false;
    }

    for (int i : c.grainIdx) {
        const SimParticle& p = pts[i];
        Sprite& sp = c.sprites[i];
        const GasStyle& style = *gasStyle(p.kind);
        const PileLook& look = pileLook(grid.sample(grid.light, sp.sx, sp.sy));
        const float shade = grid.sample(grid.dust, sp.sx, sp.sy);
        const float r = sp.size * kRefPx;
        float count = discLight(sp.sharp).light(sp.a) * r * r * sp.stretch * shade
                    * look.perLight * style.density;
        const float glow = std::min(style.glow, std::pow(std::max(0.05f, 1.f - look.share * style.density), 1.f / 2.2f));
        if (gasGlow <= 1.f) {
            // Less haze: the gas stars stay, the smooth glow fades away.
            sp.a *= glow * gasGlow;
        } else {
            // More haze: the glow returns toward the full soft cloud (2 = all of it) and
            // the gas stars that carried the missing light fade out in step.
            const float keep = glow + (1.f - glow) * (gasGlow - 1.f);
            const float gone = 1.f - std::pow(glow, 2.2f);
            count *= gone > 1e-4f ? std::max(0.f, 1.f - std::pow(keep, 2.2f)) / gone : 0.f;
            sp.a *= keep;
        }
        if (count < 0.02f) continue;
        float ux = sp.dirX, uy = sp.dirY, along = sp.stretch, across = style.across;
        if (style.orbit > 0.f) {
            const GalaxyBody& home = sim.galaxy(p.home);
            const Vec3 t = cross3(home.normal, sub3(p.pos, home.pos));
            float tx = dot3(t, cam.right), ty = dot3(t, cam.down);
            if (portrait) { const float tmp = tx; tx = -ty; ty = tmp; }
            const float tl = std::sqrt(tx * tx + ty * ty), t3 = len3(t);
            along = 1.f;
            if (tl > 1e-6f) {
                ux = tx / tl;
                uy = ty / tl;
                along = 1.f + (style.orbit - 1.f) * std::min(tl * tl / (t3 * t3), 1.f);
            }
            across /= along;
        }
        along *= sp.size;
        across *= sp.size;
        GrainCloud gc{ sp.sx, sp.sy, ux * along, uy * along, -uy * across, ux * across, count, look.faint, {},
                       mixBits(uint32_t(i) * 0x85ebca6bu + 0x1b873593u), 0 };
        starColour(sp.r, sp.g, sp.b, style.chroma, look.ceiling, gc.rgba);
        gc.top = look.top;
        c.grainClouds.push_back(gc);
    }

    std::sort(c.scratch.begin(), c.scratch.end(),
              [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first < b.first; });
    c.cloudOrder.reserve(c.scratch.size());
    for (const auto& e : c.scratch) c.cloudOrder.push_back(e.second);
}

// Power-of-2 hysteresis sizing with DynamicPattern (avoids StreamPattern BO churn).
void ensureQuadGeometry(QSGGeometryNode* node, int quadCount, int& lowFrames) {
    QSGGeometry* geo = node->geometry();
    const int have = geo ? geo->vertexCount() / 4 : 0;
    const int minCap = 1024;
    if (geo && have >= quadCount) {
        if (have > minCap && quadCount * 4 < have) {
            if (++lowFrames < 180) return;
        } else {
            lowFrames = 0;
            return;
        }
    }
    lowFrames = 0;
    int want = minCap;
    while (want < quadCount) want <<= 1;
    geo = new QSGGeometry(particleAttributeSet(), want * 4, want * 6, QSGGeometry::UnsignedIntType);
    geo->setDrawingMode(QSGGeometry::DrawTriangles);
    geo->setVertexDataPattern(QSGGeometry::DynamicPattern);
    geo->setIndexDataPattern(QSGGeometry::StaticPattern);
    auto* idx = static_cast<uint32_t*>(geo->indexData());
    for (int i = 0; i < want; ++i) {
        uint32_t v = uint32_t(i * 4);
        idx[i * 6 + 0] = v + 0;
        idx[i * 6 + 1] = v + 1;
        idx[i * 6 + 2] = v + 2;
        idx[i * 6 + 3] = v + 2;
        idx[i * 6 + 4] = v + 1;
        idx[i * 6 + 5] = v + 3;
    }
    node->setGeometry(geo);
    node->setFlag(QSGNode::OwnsGeometry, true);
}

// Static 4-byte vertex-ID buffer for GPU vertex-pull stars: coarse geometric buckets
// so Mesa's BO cache holds at most 1-2 buffers instead of accumulating linear steps.
void ensureStaticStarIds(QSGGeometryNode* node, int pointCount, int& lowFrames) {
    static constexpr int kBuckets[] = { 131072, 262144, 524288, 1048576, 1572864, 2097152, 3145728, 4194304 };
    QSGGeometry* geo = node->geometry();
    const int have = geo ? geo->vertexCount() : 0;
    if (pointCount <= 0) {
        if (!geo || have > 1) {
            geo = new QSGGeometry(starIdAttributeSet(), 1);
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
    for (int b : kBuckets) { cap = b; if (b >= pointCount) break; }
    while (cap < pointCount) cap <<= 1;
    if (geo && have >= pointCount) {
        if (have > cap && pointCount * 2 < have) {
            if (++lowFrames < 240) return;
        } else {
            lowFrames = 0;
            return;
        }
    }
    lowFrames = 0;
    geo = new QSGGeometry(starIdAttributeSet(), cap);
    geo->setDrawingMode(QSGGeometry::DrawPoints);
    geo->setVertexDataPattern(QSGGeometry::StaticPattern);
    auto* out = static_cast<float*>(geo->vertexData());
    for (int i = 0; i < cap; ++i) out[i] = float(i);
    node->setGeometry(geo);
    node->setFlag(QSGNode::OwnsGeometry, true);
    node->markDirty(QSGNode::DirtyGeometry);
}

void clearChildren(SimRootNode* root) {
    while (QSGNode* ch = root->firstChild()) {
        root->removeChildNode(ch);
        delete ch;
    }
    root->skyNode = nullptr;
    root->dustNode = nullptr;
    root->starNode = nullptr;
    root->points = nullptr;
    root->pointTexture.reset();
    root->nebulaNode = nullptr;
}

} // namespace

QSGNode* GalaxySimItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
    auto* root = static_cast<SimRootNode*>(oldNode);
    if (!root) root = new SimRootNode();

    const GalaxySimItem* src = m_source ? m_source.data() : this;
    const float W = float(width());
    const float H = float(height());
    if (W < 1.f || H < 1.f) return root;

    // Reset children cleanly if renderLayer changed after first paint.
    if (root->layer != m_renderLayer) {
        clearChildren(root);
        root->layer = m_renderLayer;
        if (m_renderLayer == 0 || m_renderLayer == 1) {
            // Sky sits first (opaque background + GPU vertex-pull sky stars).
            // Created lazily via sky::update() below and inserted at the front.
        }
        if (m_renderLayer == 0 || m_renderLayer == 2) {
            root->dustNode = new QSGGeometryNode();
            root->dustNode->setMaterial(new ParticleMaterial());
            root->dustNode->setFlag(QSGNode::OwnsMaterial, true);
            root->appendChildNode(root->dustNode);
        }
        if (m_renderLayer == 0 || m_renderLayer == 3) {
            root->starNode = new QSGGeometryNode();
            root->starNode->setMaterial(new ParticleMaterial());
            root->starNode->setFlag(QSGNode::OwnsMaterial, true);
            root->points = new QSGNode();
            root->appendChildNode(root->starNode);
            root->appendChildNode(root->points);
        }
    }

    const CameraPose cam = src->m_camera;
    const QRectF cv = (src->m_canvas.width() >= 1.0 && src->m_canvas.height() >= 1.0)
                    ? src->m_canvas : QRectF(0, 0, W, H);
    const float bright = float(src->m_brightness);

    // Above the default the sky grows slowly, reaching twice its original
    // density at the slider maximum. Put the difference into stellar discs
    // and streams, without piling still more stars into bright gas knots.
    const float count = float(src->m_look.count);
    const float extra = std::max(0.f, count - 1.f);
    const float skyCount = std::min(count, 1.f) + extra / 9.f;

    // Fast sky (baked haze + early-rejected far galaxies + GPU vertex-pull sky stars).
    if (m_renderLayer == 0 || m_renderLayer == 1) {
        sky::Params sp;
        sp.cam = cam;
        sp.canvas = cv;
        sp.width = W;
        sp.height = H;
        sp.brightness = bright;
        sp.starCount = skyCount;
        QSGNode* sn = sky::update(root->skyNode, window(), sp);
        if (sn != root->skyNode) {
            if (root->skyNode) { root->removeChildNode(root->skyNode); delete root->skyNode; }
            root->skyNode = sn;
            if (sn) root->prependChildNode(sn);
        }
        if (m_renderLayer == 1) return root;
    }

    SimEngine& sim = const_cast<GalaxySimItem*>(src)->activeEngine();
    const float CW = float(cv.width());
    const float CH = float(cv.height());
    const float centerX = float(cv.x()) + 0.5f * CW;
    const float centerY = float(cv.y()) + 0.5f * CH;
    const bool portrait = CW < CH;
    const float extentScale = std::min(std::max(CW, CH) / 1.81f, std::min(CW, CH));

    const float pulsePeriod = std::max(5.f, float(src->m_pulseSeconds));
    const float dustAmp = float(src->m_dustStrength) * 0.14f;

    const float audio = float(src->m_audioReaction);
    const galaxy::AudioPulse* pulse = src->m_sampleTime >= 0.0 ? src->m_localPulse.get() : &galaxy::AudioPulse::live();
    if (pulse && (audio <= 0.f || pulse->idle())) pulse = nullptr;
    const uint64_t pulseSerial = pulse ? pulse->serial() : 0;

    SpriteCache& c = spriteCache();
    const float gridW = 0.5f * CW / extentScale + 0.25f, gridH = 0.5f * CH / extentScale + 0.25f;
    if (gridW > c.gridW || gridH > c.gridH) {
        c.gridW = std::max(c.gridW, gridW);
        c.gridH = std::max(c.gridH, gridH);
        c.valid = false;
    }
    if (!c.valid || c.engineId != sim.id() || c.serial != sim.serial() || !samePose(c.cam, cam)
        || c.pulsePeriod != pulsePeriod || c.dustAmp != dustAmp || c.bright != bright || c.portrait != portrait
        || c.pulse != pulse || c.pulseSerial != pulseSerial || (pulse && c.audio != audio) || c.look != src->m_look) {
        buildSprites(c, sim, cam, pulsePeriod, dustAmp, bright, portrait, pulse, audio, src->m_look);
        c.look = src->m_look;
        c.pulse = pulse;
        c.pulseSerial = pulseSerial;
        c.audio = audio;
        c.valid = true;
        c.engineId = sim.id();
        c.serial = sim.serial();
        c.cam = cam;
        c.pulsePeriod = pulsePeriod;
        c.dustAmp = dustAmp;
        c.bright = bright;
        c.portrait = portrait;
    }

    // Write visible quads directly into QSGGeometry (tight effective radius for soft clouds,
    // smooth energy-conserving stochastic LOD for giant overlapping additive gas clouds > 64 px
    // so close-ups like Fornax A avoid 45x 4K overdraw with zero popping and exact mean light,
    // compact 28-byte vertex, zero duplicate ParticleVertex scratch buffer).
    struct VisQuad { int idx; float alpha; float rEff; };
    static std::vector<VisQuad> visQuads;
    auto fill = [&](QSGGeometryNode* node, const std::vector<int>& order, int& lowFrames) {
        visQuads.clear();
        visQuads.reserve(order.size());
        for (int idx : order) {
            const Sprite& sp = c.sprites[idx];
            if (sp.a <= 0.0005f) continue;
            const float px = centerX + sp.sx * extentScale;
            const float py = centerY + sp.sy * extentScale;
            const float minPx = (sp.sharp > 6.f) ? 1.80f : 3.0f;
            const float rawPxR = std::max(sp.size * extentScale, minPx);
            float alpha = sp.a;
            // Skip additive smooth clouds whose peak value rounds to 0/255 in an 8-bit target.
            if (sp.absorb <= 0.1f && sp.sharp <= 4.2f && sp.kind != KindCoreGlow) {
                const float peak = std::max({sp.r, sp.g, sp.b}) * alpha;
                if (peak < 0.0018f) continue;
                // Gentle continuous stochastic LOD for huge overlapping additive clouds (> 80 px),
                // capped at f >= 0.28 so individual clouds never swell into noticeable bright puffs.
                if (rawPxR > 80.f) {
                    const float f = std::max(0.28f, 80.f / rawPxR);
                    const float u = float(mixBits(uint32_t(idx) * 0x2c1b3c6du + 0x9e3779b9u) & 0xFFFFu) * (1.f / 65536.f);
                    if (u >= f) continue;
                    const float w = 1.f - smoothstep(0.8f * f, f, u);
                    alpha *= w / (0.9f * f);
                    if (alpha <= 0.0005f) continue;
                }
            }
            const float rEff = (sp.sharp <= 4.2f) ? tightCloudRadius(alpha) : 1.f;
            const float pxR = rawPxR * rEff;
            const float reach = pxR * sp.stretch;
            if (px < -reach || px > W + reach || py < -reach || py > H + reach) continue;
            visQuads.push_back({ idx, alpha, rEff });
        }
        const int n = int(visQuads.size());
        ensureQuadGeometry(node, n, lowFrames);
        auto* out = static_cast<ParticleVertex*>(node->geometry()->vertexData());
        const int total = node->geometry()->vertexCount();
        for (int k = 0; k < n; ++k) {
            const VisQuad& vq = visQuads[k];
            const Sprite& sp = c.sprites[vq.idx];
            const float px = centerX + sp.sx * extentScale;
            const float py = centerY + sp.sy * extentScale;
            const float minPx = (sp.sharp > 6.f) ? 1.80f : 3.0f;
            const float pxR = std::max(sp.size * extentScale, minPx) * vq.rEff;
            const float reach = pxR * sp.stretch;
            const float dx = -sp.dirY * pxR, dy = sp.dirX * pxR;
            const float ex = sp.dirX * reach, ey = sp.dirY * reach;
            const uint8_t rb = toU8(sp.r), gb = toU8(sp.g), bb = toU8(sp.b), ab = toU8(sp.absorb);
            ParticleVertex* q = out + k * 4;
            q[0] = { px - dx - ex, py - dy - ey, -vq.rEff, -vq.rEff, rb, gb, bb, ab, vq.alpha, sp.sharp };
            q[1] = { px + dx - ex, py + dy - ey,  vq.rEff, -vq.rEff, rb, gb, bb, ab, vq.alpha, sp.sharp };
            q[2] = { px - dx + ex, py - dy + ey, -vq.rEff,  vq.rEff, rb, gb, bb, ab, vq.alpha, sp.sharp };
            q[3] = { px + dx + ex, py + dy + ey,  vq.rEff,  vq.rEff, rb, gb, bb, ab, vq.alpha, sp.sharp };
        }
        if (total > n * 4)
            std::memset(static_cast<void*>(out + n * 4), 0, size_t(total - n * 4) * sizeof(ParticleVertex));
        node->markDirty(QSGNode::DirtyGeometry);
    };

    if (root->dustNode) fill(root->dustNode, c.cloudOrder, root->dustLowFrames);
    if (m_renderLayer == 2) return root;

    if (root->starNode) fill(root->starNode, c.starOrder, root->starLowFrames);

    // ---- GPU vertex-pull one-pixel stars ------------------------------------
    if (root->points && window()) {
        const float dpr = float(window()->effectiveDevicePixelRatio());
        const QPointF o0 = mapToScene(QPointF(0.0, 0.0));
        const QPointF o1 = mapToScene(QPointF(1.0, 0.0)) - o0, o2 = mapToScene(QPointF(0.0, 1.0)) - o0;
        const float devX = std::max(1e-3f, dpr * float(std::hypot(o1.x(), o1.y())));
        const float devY = std::max(1e-3f, dpr * float(std::hypot(o2.x(), o2.y())));
        const float pxScale = extentScale * std::sqrt(devX * devY) / kRefPx;
        const float thin = std::min(pxScale * pxScale, 2.f);
        const float keep = std::min(std::sqrt(thin), 1.f);
        // "Star count" thins the star particles below 1 and scales the soft and gas
        // stars both ways; each star keeps its brightness.
        const uint32_t keepBelow = uint32_t(keep * std::min(count, 1.f) * 1024.f);
        const StarTables& tb = starTables();

        // Reference 4K frame: ~242k sky stars and ~165k faint stellar
        // companions per unit. Compensate for the original target's slight
        // undershoot at high settings (~12M drawn for a 12.5M target).
        const float softCount = float(kSoftExtra) * keep * (count + 1.6f * extra);
        const int starStride = 1 + int(std::ceil(softCount));
        const float invDev = 1.f / std::min(devX, devY);
        const float starScaleX = W + 1024.f, starScaleY = H + 1024.f;

        // Compact CPU staging buffers (~0.75-1.25 MB total, vs 64 MB StarVertex vector before).
        static std::vector<uint8_t> soloBuf;   // 16 bytes (4 texels) per solo star
        static std::vector<uint8_t> softBuf;   // 16 bytes (4 texels) per soft-bringing star
        static std::vector<uint8_t> cloudBuf;  // 24 bytes (6 texels) per visible grain cloud
        static std::vector<uint8_t> chunkBuf;  //  4 bytes (1 texel)  per 4-star grain chunk
        soloBuf.clear();
        softBuf.clear();
        cloudBuf.clear();
        chunkBuf.clear();

        // hidePrimary: only the star's soft stars are drawn (a lifted bright star
        // keeps the soft stars of its own, dimmer light).
        auto pushStar = [&](float x, float y, const uint8_t* rgba, float light, float reach, float softFade, uint32_t seed,
                            bool hidePrimary = false) {
            const float w = softFade > 0.f ? softFade * softWeightFast(light, rgba[3]) : 0.f;
            if (hidePrimary && !(w > 0.f && softCount > 0.f)) return;
            auto& dst = (w > 0.f && softCount > 0.f) ? softBuf : soloBuf;
            const size_t off = dst.size();
            dst.resize(off + 16);
            uint8_t* p = dst.data() + off;
            const uint16_t ux = encodeU16(x, -512.f, starScaleX);
            const uint16_t uy = encodeU16(y, -512.f, starScaleY);
            const uint16_t ul = encodeLightU16(light);
            const uint16_t us = uint16_t(seed & 0xFFFFu);
            p[0] = uint8_t(ux & 0xFFu); p[1] = uint8_t(ux >> 8);
            p[2] = uint8_t(uy & 0xFFu); p[3] = uint8_t(uy >> 8);
            p[4] = rgba[0]; p[5] = rgba[1]; p[6] = rgba[2]; p[7] = rgba[3];
            p[8] = uint8_t(ul & 0xFFu); p[9] = uint8_t(ul >> 8);
            p[10] = toU8(w);
            p[11] = uint8_t(clampf(reach - 2.f, 0.f, 255.f) + 0.5f);
            p[12] = uint8_t(us & 0xFFu); p[13] = uint8_t(us >> 8);
            p[14] = hidePrimary ? 255u : 0u; p[15] = 255u;
        };

        const float lightScale = thin / keep;
        const float compThin = std::min(thin, 1.f);
        for (const PixelStar& st : c.pixelStars) {
            const float px = centerX + st.sx * extentScale, py = centerY + st.sy * extentScale;
            const float reach = std::max(st.spread * pxScale, 3.f);
            // Match the wider scatter in star.vert at screen boundaries.
            const float spread = softCount > kSoftExtra ? 2.5f * (reach + 0.5f) : reach;
            const float edge = st.soft > 0.f ? std::max(8.f, (spread + st.far + 1.f) * invDev) : 8.f;
            if (px < -edge || px > W + edge || py < -edge || py > H + edge || (st.seed >> 4 & 1023u) >= keepBelow) continue;

            if (st.lift) {
                const float lifted = std::max(st.light * lightScale, kBrightLift * float(st.rgba[3]) / 255.f);
                pushStar(px, py, st.rgba, lifted, reach, 0.f, st.seed ^ 0x2545f491u);
                pushStar(px, py, st.rgba, st.light * lightScale, reach, st.soft, st.seed ^ 0x2545f491u, true);
            } else {
                pushStar(px, py, st.rgba, st.light * lightScale, reach, st.soft, st.seed ^ 0x2545f491u);
            }

            const float held = std::min(st.light, float(st.rgba[3]) / 255.f);
            uint32_t h = st.seed;
            const float comps = st.comps * compThin;
            int usedX[8], usedY[8], nUsed = 0;
            for (int k = 0; float(k) < comps; ++k) {
                int ix = 0, iy = 0;
                for (int tries = 0; tries < 4; ++tries) {
                    h = mixBits(h + 0x9e3779b9u);
                    const float dist = st.near + (st.far - st.near) * float(h & 255u) / 255.f;
                    const int x = int(std::lround(dist * tb.dirX[h >> 8 & 255u]));
                    const int y = int(std::lround(dist * tb.dirY[h >> 8 & 255u]));
                    bool taken = std::abs(x) <= 1 && std::abs(y) <= 1;
                    for (int u = 0; u < nUsed && !taken; ++u)
                        taken = std::abs(usedX[u] - x) <= 1 && std::abs(usedY[u] - y) <= 1;
                    if (!taken) {
                        ix = x; iy = y;
                        if (nUsed < 8) { usedX[nUsed] = x; usedY[nUsed] = y; ++nUsed; }
                        break;
                    }
                }
                if (ix == 0 && iy == 0) continue;
                float light = st.knot ? held * kKnotComp : held * tb.comp[h >> 16 & 255u];
                if (float(k + 1) > comps) light *= comps - float(k);
                pushStar(px + float(ix) / devX, py + float(iy) / devY, st.rgba,
                         light * lightScale, reach, st.soft, h ^ 0x2545f491u);
            }
        }

        // First scan visible GrainClouds to compute cloudPad (usually 4096 px, wider in --focus zoom).
        static std::vector<int> visClouds;
        visClouds.clear();
        visClouds.reserve(c.grainClouds.size());
        float cloudPad = 4096.f;
        for (int gi = 0; gi < int(c.grainClouds.size()); ++gi) {
            const GrainCloud& g = c.grainClouds[gi];
            const float n = g.count * thin * count;
            if (n < 0.02f) continue;
            const float cx = centerX + g.sx * extentScale, cy = centerY + g.sy * extentScale;
            const float ax = g.ax * extentScale, ay = g.ay * extentScale;
            const float bx = g.bx * extentScale, by = g.by * extentScale;
            const float rx = std::abs(ax) + std::abs(bx), ry = std::abs(ay) + std::abs(by);
            if (cx < -rx || cx > W + rx || cy < -ry || cy > H + ry) continue;
            visClouds.push_back(gi);
            const float need = std::max({std::abs(ax), std::abs(ay), std::abs(bx), std::abs(by),
                                         -cx, cx - W, -cy, cy - H});
            if (need + 64.f > cloudPad) cloudPad = need + 64.f;
        }

        constexpr int kChunkStars = 4; // 4 primary stars x 9 slots = 36 vertices/chunk
        const float cloudSpanX = W + 2.f * cloudPad;
        const float cloudSpanY = H + 2.f * cloudPad;
        const float axisSpan = 2.f * cloudPad;
        cloudBuf.reserve(visClouds.size() * 24);
        for (int ci = 0; ci < int(visClouds.size()); ++ci) {
            const GrainCloud& g = c.grainClouds[visClouds[ci]];
            const float cx = centerX + g.sx * extentScale, cy = centerY + g.sy * extentScale;
            const float ax = g.ax * extentScale, ay = g.ay * extentScale;
            const float bx = g.bx * extentScale, by = g.by * extentScale;
            // Keep eighth-star fades on small clouds. Large clouds can now
            // exceed 8191 primaries, so use the full 16-bit range there.
            const float n = g.count * thin * count;
            const bool large = n >= 8192.f;
            const float units = large ? 1.f : 8.f;
            const uint16_t nEnc = uint16_t(clampf(n * units + 0.5f, 1.f, 65535.f));
            const float nQuant = float(nEnc) / units;
            const int m = int(std::ceil(nQuant));

            const size_t off = cloudBuf.size();
            cloudBuf.resize(off + 24);
            uint8_t* p = cloudBuf.data() + off;
            const uint16_t ucx = encodeU16(cx, -cloudPad, cloudSpanX);
            const uint16_t ucy = encodeU16(cy, -cloudPad, cloudSpanY);
            const uint16_t uax = encodeU16(ax, -cloudPad, axisSpan);
            const uint16_t uay = encodeU16(ay, -cloudPad, axisSpan);
            const uint16_t ubx = encodeU16(bx, -cloudPad, axisSpan);
            const uint16_t uby = encodeU16(by, -cloudPad, axisSpan);
            const uint16_t ul  = encodeLightU16(g.light);
            const uint16_t usd = uint16_t(g.seed & 0xFFFFu);
            p[0]  = uint8_t(ucx & 0xFFu); p[1]  = uint8_t(ucx >> 8);
            p[2]  = uint8_t(ucy & 0xFFu); p[3]  = uint8_t(ucy >> 8);
            p[4]  = uint8_t(uax & 0xFFu); p[5]  = uint8_t(uax >> 8);
            p[6]  = uint8_t(uay & 0xFFu); p[7]  = uint8_t(uay >> 8);
            p[8]  = uint8_t(ubx & 0xFFu); p[9]  = uint8_t(ubx >> 8);
            p[10] = uint8_t(uby & 0xFFu); p[11] = uint8_t(uby >> 8);
            p[12] = g.rgba[0]; p[13] = g.rgba[1]; p[14] = g.rgba[2]; p[15] = g.rgba[3];
            p[16] = uint8_t(nEnc & 0xFFu); p[17] = uint8_t(nEnc >> 8);
            p[18] = uint8_t(ul & 0xFFu);   p[19] = uint8_t(ul >> 8);
            p[20] = g.top;
            p[21] = uint8_t(usd & 0xFFu);  p[22] = uint8_t(usd >> 8);
            p[23] = large ? 0u : 255u;

            for (int j0 = 0; j0 < m; j0 += kChunkStars) {
                const size_t co = chunkBuf.size();
                chunkBuf.resize(co + 4);
                chunkBuf[co + 0] = uint8_t(ci & 0xFF);
                chunkBuf[co + 1] = uint8_t((ci >> 8) & 0xFF);
                chunkBuf[co + 2] = uint8_t(j0 & 0xFF);
                chunkBuf[co + 3] = uint8_t((j0 >> 8) & 0xFF);
            }
        }

        const int soloCount  = int(soloBuf.size() / 16);
        const int softCountN = int(softBuf.size() / 16);
        const int cloudCount = int(cloudBuf.size() / 24);
        const int chunkCount = int(chunkBuf.size() / 4);

        const int soloTexBase  = 0;
        const int softTexBase  = soloTexBase + soloCount * 4;
        const int cloudTexBase = softTexBase + softCountN * 4;
        const int chunkTexBase = cloudTexBase + cloudCount * 6;
        const int totalTexels  = chunkTexBase + chunkCount;

        constexpr int kTexW = 1024;
        const int usedH = std::max(1, (totalTexels + kTexW - 1) / kTexW);
        const int allocH = ((usedH + 63) / 64) * 64;
        if (root->pointImg.width() != kTexW || root->pointImg.height() < usedH || root->pointImg.height() > allocH + 256) {
            root->pointImg = QImage(kTexW, allocH, QImage::Format_RGBA8888_Premultiplied);
        }
        uint8_t* dst = root->pointImg.bits();
        if (!soloBuf.empty())  std::memcpy(dst + size_t(soloTexBase) * 4,  soloBuf.data(),  soloBuf.size());
        if (!softBuf.empty())  std::memcpy(dst + size_t(softTexBase) * 4,  softBuf.data(),  softBuf.size());
        if (!cloudBuf.empty()) std::memcpy(dst + size_t(cloudTexBase) * 4, cloudBuf.data(), cloudBuf.size());
        if (!chunkBuf.empty()) std::memcpy(dst + size_t(chunkTexBase) * 4, chunkBuf.data(), chunkBuf.size());

        QImage texView(root->pointImg.constBits(), kTexW, usedH, kTexW * 4, QImage::Format_RGBA8888_Premultiplied);
        root->pointTexture.reset(window()->createTextureFromImage(texView, QQuickWindow::TextureHasAlphaChannel));
        root->pointTexture->setFiltering(QSGTexture::Nearest);
        root->pointTexture->setHorizontalWrapMode(QSGTexture::ClampToEdge);
        root->pointTexture->setVerticalWrapMode(QSGTexture::ClampToEdge);

        StarPullUniforms u{};
        u.texInvW = 1.f / float(kTexW);
        u.texInvH = 1.f / float(usedH);
        u.texW = float(kTexW);
        u.screen[0] = W;
        u.screen[1] = H;
        u.screen[2] = 1.f / devX;
        u.screen[3] = 1.f / devY;
        u.softParams[0] = softCount;
        u.softParams[1] = cloudPad;
        // Gas stars' share picked to be bright: q >= cut (246/256 at the default 4%).
        u.softParams[2] = kBrightLift;
        u.softParams[3] = 1.f - (float(src->m_look.bright) / kTopShare) * (10.f / 256.f);

        // At high targets one screen can exceed 2^24 vertices, where float
        // IDs start skipping stars. Restart IDs at zero on whole records,
        // keeping the same packed texture and stable seeds across batches.
        constexpr int batchSize = 1 << 22;
        constexpr int chunkStride = kChunkStars * (1 + kSoftExtra);
        int solo = 0, soft = 0, chunk = 0;
        QSGNode* next = root->points->firstChild();
        while (solo < soloCount || soft < softCountN || chunk < chunkCount) {
            auto* batch = static_cast<StarBatch*>(next);
            if (batch) next = batch->nextSibling();
            else {
                batch = new StarBatch();
                root->points->appendChildNode(batch);
            }
            const int solos = std::min(soloCount - solo, batchSize);
            const int groups = std::min(softCountN - soft, (batchSize - solos) / starStride);
            const int softEnd = solos + groups * starStride;
            const int chunks = std::min(chunkCount - chunk, (batchSize - softEnd) / chunkStride);
            const int vertices = softEnd + chunks * chunkStride;
            ensureStaticStarIds(batch, vertices, batch->lowFrames);
            auto* mat = static_cast<StarPullMaterial*>(batch->material());
            mat->dataTex = root->pointTexture.get();
            mat->u = u;
            mat->u.counts[0] = float(solos);
            mat->u.counts[1] = float(softEnd);
            mat->u.counts[2] = float(vertices);
            mat->u.counts[3] = float(starStride);
            mat->u.texBases[0] = float(soloTexBase + solo * 4);
            mat->u.texBases[1] = float(softTexBase + soft * 4);
            mat->u.texBases[2] = float(cloudTexBase);
            mat->u.texBases[3] = float(chunkTexBase + chunk);
            batch->markDirty(QSGNode::DirtyMaterial);
            solo += solos;
            soft += groups;
            chunk += chunks;
        }
        while (next) {
            QSGNode* unused = next;
            next = next->nextSibling();
            root->points->removeChildNode(unused);
            delete unused;
        }
    }

    // ---- Window nebulae -----------------------------------------------------
    if (src->m_windowNebula > 0.0 && !src->m_windows.empty()) {
        const float level = pulse ? audio * pulse->level() : 0.f;
        nebula::Frame frame;
        frame.time = sim.animTime();
        frame.glow = float(src->m_windowNebula) * bright * (1.f + kNebulaGlow * level);
        frame.dust = std::min(1.5f, float(src->m_windowNebula));
        frame.swell = kNebulaSwell * level;
        const bool changed = m_windowsDirty || src->m_windowsDirty || root->nebulaW != W || root->nebulaH != H;
        QSGGeometryNode* node = nebula::update(root->nebulaNode, window(), src->m_windows, W, H, changed, frame);
        if (node && !root->nebulaNode) root->appendChildNode(node);
        root->nebulaNode = node;
    } else if (root->nebulaNode) {
        root->removeChildNode(root->nebulaNode);
        delete root->nebulaNode;
        root->nebulaNode = nullptr;
    }
    m_windowsDirty = false;
    root->nebulaW = W;
    root->nebulaH = H;

    return root;
}
