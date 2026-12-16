// SPDX-License-Identifier: MIT
#include "GalaxySimItem.h"
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kTau = 6.28318530717958647692f;

struct ParticleVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
    float sharp, absorb;
};

static const QSGGeometry::AttributeSet& particleAttributeSet() {
    static QSGGeometry::Attribute attrs[] = {
        QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),  // pos
        QSGGeometry::Attribute::create(1, 2, QSGGeometry::FloatType, false), // uv
        QSGGeometry::Attribute::create(2, 4, QSGGeometry::FloatType, false), // color
        QSGGeometry::Attribute::create(3, 2, QSGGeometry::FloatType, false), // params
    };
    static QSGGeometry::AttributeSet set = { 4, sizeof(ParticleVertex), attrs };
    return set;
}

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

class ParticleMaterial : public QSGMaterial {
public:
    ParticleMaterial() {
        setFlag(Blending, true);
    }
    QSGMaterialType* type() const override {
        static QSGMaterialType t;
        return &t;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override {
        return new ParticleMaterialShader();
    }
    int compare(const QSGMaterial* other) const override {
        return this == other ? 0 : (this < other ? -1 : 1);
    }
};

struct SimRootNode : public QSGNode {
    QSGGeometryNode* dustNode = nullptr;
    QSGGeometryNode* starNode = nullptr;
    QSGGeometryNode* nebulaNode = nullptr; // window nebulae, only while there are some
    float nebulaW = 0.f, nebulaH = 0.f;
};

inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline float len3(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline Vec3 sub3(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// How a galaxy answers sound at audio reaction 1. Each radius of the disc shows
// one frequency of the galaxy's range; these are for a frequency at full level.
constexpr float kPulseLift      = 0.035f; // stars rise out of the disc plane by this fraction of the disc radius...
constexpr float kPulseSwell     = 0.020f; // ... move outward by this fraction of their own radius
constexpr float kPulseGlint     = 0.22f;  // ... and brighten by this fraction
constexpr float kPulseGlowFlare = 0.18f;  // the nucleus glow brightens with the galaxy's average level
constexpr float kPulseGlowSwell = 0.04f;  // ... and widens
constexpr float kPulsePace      = 0.25f;  // the simulation runs this much faster at full loudness
constexpr float kNebulaGlow     = 0.18f;  // window nebulae brighten by this much at full loudness...
constexpr float kNebulaSwell    = 0.06f;  // ... and reach this much further

struct SharedSettings {
    bool  initialized = false;
    qreal speed = 1.0;
    qreal cameraOrbitMinutes = 20.0;
    bool  span = false;
    qreal audioReaction = 1.0;
    std::vector<GalaxySimItem*> items;
};
SharedSettings& shared() {
    static SharedSettings s;
    return s;
}

// One frame clock for every screen. Each tick advances the shared simulation
// exactly once and then asks every active screen to redraw, so all screens show
// the same instant and the physics runs once per frame however many screens there are.
class FrameDriver {
public:
    static FrameDriver& instance() {
        static FrameDriver d;
        return d;
    }
    // Start, stop or retime the clock to suit the screens that currently want frames.
    void refresh() {
        int interval = 0;
        for (GalaxySimItem* item : shared().items) {
            if (!item->wantsFrames()) continue;
            const int ms = item->frameIntervalMs();
            interval = interval == 0 ? ms : std::min(interval, ms);
        }
        // Listen only while something is being drawn that reacts to sound.
        const SharedSettings& sh = shared();
        galaxy::AudioPulse::live().configure(sh.audioReaction > 0.0 && !sh.items.empty(), interval != 0);
        if (interval == 0) {
            if (m_timer) m_timer->stop();
            m_running = false;
            return;
        }
        if (!m_timer) {
            m_timer = new QTimer(QCoreApplication::instance());
            m_timer->setTimerType(Qt::PreciseTimer);
            QObject::connect(m_timer, &QTimer::timeout, m_timer, [this] { tick(); });
        }
        if (!m_running || m_timer->interval() != interval) {
            if (!m_running) m_clock.invalidate();
            m_timer->start(interval);
            m_running = true;
        }
    }

private:
    void tick() {
        const SharedSettings& sh = shared();
        if (m_clock.isValid()) {
            const float dt = std::min(float(m_clock.restart()) * 0.001f, 0.25f);
            galaxy::AudioPulse& pulse = galaxy::AudioPulse::live();
            pulse.update(dt);
            // Sound quickens the galaxies a little. The camera keeps its own pace,
            // or the whole view would surge with the music.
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
    QPointer<QTimer> m_timer; // owned by the application object
    QElapsedTimer m_clock;
    bool m_running = false;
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

bool GalaxySimItem::wantsFrames() const {
    // At speed 0 nothing moves, so there is nothing to step or redraw.
    return m_running && isVisible() && m_sampleTime < 0.0 && m_speed > 0.0;
}

int GalaxySimItem::frameIntervalMs() const {
    return std::max(16, int(std::lround(1000.0 / std::max(10, m_frameRate))));
}

void GalaxySimItem::liveFrame() {
    refreshCamera();
    update();
}

void GalaxySimItem::setFocusGalaxy(int v) {
    if (m_focusGalaxy == v) return;
    m_focusGalaxy = v;
    activeEngine().setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
    refreshCamera();
    emit focusGalaxyChanged();
    update();
}

void GalaxySimItem::setFocusZoom(qreal v) {
    if (qFuzzyCompare(m_focusZoom, v)) return;
    m_focusZoom = v;
    activeEngine().setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
    refreshCamera();
    emit focusGalaxyChanged();
    update();
}

void GalaxySimItem::componentComplete() {
    QQuickItem::componentComplete();
    SharedSettings& sh = shared();
    sh.items.push_back(this);
    if (!sh.initialized) {
        // First screen up seeds the shared values from its own config.
        sh.initialized = true;
        sh.speed = m_speed;
        sh.cameraOrbitMinutes = m_cameraOrbitMinutes;
        sh.span = m_span;
        sh.audioReaction = m_audioReaction;
    } else {
        // Later screens fall in line with the ones already running.
        adoptShared(sh.speed, sh.cameraOrbitMinutes, sh.span, sh.audioReaction);
    }
    FrameDriver::instance().refresh();
}

void GalaxySimItem::publishShared() {
    if (!isComponentComplete()) return; // initial bindings are not user changes
    SharedSettings& sh = shared();
    sh.initialized = true;
    sh.speed = m_speed;
    sh.cameraOrbitMinutes = m_cameraOrbitMinutes;
    sh.span = m_span;
    sh.audioReaction = m_audioReaction;
    const auto items = sh.items; // adoptShared can re-enter via QML write-back
    for (GalaxySimItem* item : items) {
        if (item != this) item->adoptShared(sh.speed, sh.cameraOrbitMinutes, sh.span, sh.audioReaction);
    }
    FrameDriver::instance().refresh(); // the audio reaction may have been switched on or off
}

void GalaxySimItem::adoptShared(qreal speed, qreal cameraOrbitMinutes, bool span, qreal audioReaction) {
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
    update();
}

void GalaxySimItem::resampleIfFixed() {
    if (m_sampleTime < 0.0) return;
    // The fixed-time simulation depends on the speed it was stepped at, so start over.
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
    update();
}

void GalaxySimItem::setWindows(const QVariantList& v) {
    if (v == m_windowList) return;
    m_windowList = v;
    m_windows = nebula::parse(v);
    m_windowsDirty = true;
    emit windowsChanged();
    // Redraw now in case the scene is stopped (speed 0); while it is paused
    // because a window covers the screen there is nothing to see.
    if (m_windowNebula > 0.0 && m_running) update();
}

void GalaxySimItem::setWindowNebula(qreal v) {
    v = std::clamp(v, 0.0, 2.0);
    if (qFuzzyCompare(m_windowNebula + 1.0, v + 1.0)) return;
    m_windowNebula = v;
    m_windowsDirty = true;
    emit windowNebulaChanged();
    update();
}

void GalaxySimItem::setAudioTestBpm(qreal v) {
    v = std::max(0.0, v);
    if (qFuzzyCompare(m_audioTestBpm + 1.0, v + 1.0)) return;
    m_audioTestBpm = v;
    syncLocalPulse();
    emit audioTestBpmChanged();
    update();
}

// Fixed-time renders cannot listen to anything, so they answer a made-up sound.
void GalaxySimItem::syncLocalPulse() {
    if (m_sampleTime < 0.0 || m_audioTestBpm <= 0.0) {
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
    update(); // the scene may be paused, so repaint at the new size now
}

void GalaxySimItem::setSpeed(qreal v) {
    v = std::clamp(v, 0.0, 4.0);
    if (qFuzzyCompare(m_speed + 1.0, v + 1.0)) return;
    m_speed = v;
    updateTimerState();
    resampleIfFixed();
    emit speedChanged();
    publishShared();
    update();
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
    update();
}

void GalaxySimItem::refreshCamera() {
    m_camera = activeEngine().camera();
    emit cameraChanged();
}

QMatrix4x4 GalaxySimItem::cameraBasis() const {
    const CameraPose& c = m_camera;
    return QMatrix4x4(c.right.x, c.down.x, c.back.x, 0.f,
                      c.right.y, c.down.y, c.back.y, 0.f,
                      c.right.z, c.down.z, c.back.z, 0.f,
                      0.f,       0.f,      0.f,      1.f);
}

qreal GalaxySimItem::focalLength() const {
    return qreal(m_camera.distance * m_camera.zoom);
}

void GalaxySimItem::setCameraOrbitMinutes(qreal v) {
    v = std::clamp(v, 0.0, 600.0);
    if (qFuzzyCompare(m_cameraOrbitMinutes + 1.0, v + 1.0)) return;
    m_cameraOrbitMinutes = v;
    resampleIfFixed();
    emit cameraOrbitMinutesChanged();
    publishShared();
    update();
}

void GalaxySimItem::setRunning(bool v) {
    if (m_running == v) return;
    m_running = v;
    updateTimerState();
    if (m_running && m_windowsDirty) update(); // windows moved while it was paused
    emit runningChanged();
}

void GalaxySimItem::setPulseSeconds(qreal v) {
    if (qFuzzyCompare(m_pulseSeconds, v)) return;
    m_pulseSeconds = v;
    emit pulseSecondsChanged();
    update();
}

void GalaxySimItem::setDustStrength(qreal v) {
    if (qFuzzyCompare(m_dustStrength, v)) return;
    m_dustStrength = v;
    emit dustStrengthChanged();
    update();
}

void GalaxySimItem::setBrightness(qreal v) {
    if (qFuzzyCompare(m_brightness, v)) return;
    m_brightness = v;
    emit brightnessChanged();
    update();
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
    if (m_sampleTime >= 0.0) {
        if (!m_localSim) m_localSim = std::make_unique<SimEngine>();
        m_localSim->setFocusGalaxy(m_focusGalaxy, float(m_focusZoom));
        m_localSim->advanceToTime(double(m_sampleTime), float(m_speed), float(m_cameraOrbitMinutes));
    }
    syncLocalPulse();
    refreshCamera();
    emit sampleTimeChanged();
    update();
}

void GalaxySimItem::updateTimerState() {
    FrameDriver::instance().refresh();
}

SimEngine& GalaxySimItem::activeEngine() {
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

// A particle as the camera sees it, in scene units: everything about its
// appearance that does not depend on which screen is drawing it.
struct Sprite {
    float sx, sy;       // position on the image plane, measured from the canvas centre
    float size;         // radius, perspective already applied
    float r, g, b, a;
    float sharp, absorb;
    float dirX, dirY, stretch;
};

// All screens look through the same camera at the same simulation, so the
// projection is done once per frame and shared; each screen then only places the
// sprites on its own part of the canvas.
struct SpriteCache {
    bool valid = false;
    uint64_t engineId = 0, serial = 0;
    CameraPose cam;
    float pulsePeriod = 0.f, dustAmp = 0.f, bright = 0.f;
    bool portrait = false;
    const galaxy::AudioPulse* pulse = nullptr; // null while nothing is pulsing
    uint64_t pulseSerial = 0;
    float audio = 0.f;
    std::vector<Sprite> sprites;          // one per particle
    std::vector<int> cloudOrder;          // volumetric particles, back to front
    std::vector<int> starOrder;           // everything else
    std::vector<std::pair<float, int>> scratch;
};
SpriteCache& spriteCache() {
    static SpriteCache c;
    return c;
}
inline bool samePose(const CameraPose& a, const CameraPose& b) {
    return std::memcmp(&a, &b, sizeof(CameraPose)) == 0;
}

// 'pulse' is the sound the galaxies are answering, or null when there is none;
// 'audio' is the reaction strength.
void buildSprites(SpriteCache& c, const SimEngine& sim, const CameraPose& cam,
                  float pulsePeriod, float dustAmp, float bright, bool portrait,
                  const galaxy::AudioPulse* pulse, float audio) {
    const auto& pts = sim.particles();
    const GalaxyBody& gold = sim.galaxy(0);
    const GalaxyBody& grey = sim.galaxy(1);
    const float camZoom = cam.zoom;
    const float zCam = cam.distance;
    const float pulsePhase = float(std::fmod(sim.animTime() / double(pulsePeriod), 1000.0)) * kTau;
    const int focus = sim.focusGalaxy();

    // The wave each galaxy is showing right now, nucleus outward.
    constexpr int kProfile = galaxy::AudioPulse::kProfile;
    float waveLevel[kGalaxies][kProfile];  // how strongly each radius is sounding
    float waveLift[kGalaxies][kProfile];   // the same about its average, as a height above the disc
    float waveMean[kGalaxies];
    float waveScale[kGalaxies];            // distance from the nucleus -> position in the profile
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

    for (int i = 0; i < int(pts.size()); ++i) {
        const SimParticle& p = pts[i];
        // Sound: the star's distance from its nucleus picks a frequency, and
        // while that frequency sounds the star rises a little out of the disc,
        // drifts outward and brightens. This is only how the star is drawn; the
        // physics never feels it.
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

        // World -> camera space: screen x, screen y, and depth toward the eye
        Vec3 rel = sub3(pos, cam.target);
        float depth = dot3(rel, cam.back);
        float eyeDist = zCam - depth;
        float persp = zCam / std::max(0.16f * zCam, eyeDist);
        // Anything drifting right past the lens fades out instead of ballooning
        float nearFade = smoothstep(0.20f * zCam, 0.42f * zCam, eyeDist);

        float sx = dot3(rel, cam.right) * persp * camZoom;
        float sy = dot3(rel, cam.down) * persp * camZoom;
        if (portrait) {
            float tmp = sx;
            sx = -sy;
            sy = tmp;
        }

        // Compute live color, alpha, and velocity stretch based on real 3D physical state
        float r = p.r, g = p.g, b = p.b;
        float alpha = p.baseAlpha;
        float stretch = 1.f;
        float dirX = 0.f, dirY = 1.f;
        float sharp = p.sharpness;
        float absorb = p.absorb;

        if (p.kind == KindCoreGlow) {
            float pMod = 1.f + dustAmp * 0.45f * std::sin(pulsePhase + p.seed * 1.2f);
            alpha *= pMod * bright;
        } else if (p.kind == KindGoldJet) {
            float ageFrac = clampf(p.age / std::max(0.05f, p.maxAge), 0.f, 1.f);
            float dGold = len3(sub3(p.pos, gold.pos));
            float fade = smoothstep(0.f, 0.05f, ageFrac) * (1.f - smoothstep(0.50f, 1.f, ageFrac));
            // The jet is spent within about half a unit of the nucleus
            float distFade = std::exp(-7.5f * dGold);
            alpha *= fade * distFade * bright;

            // Stretch jet sparks/clouds along their actual 3D velocity vector!
            float vx = dot3(p.vel, cam.right), vy = dot3(p.vel, cam.down);
            if (portrait) { float t = vx; vx = -vy; vy = t; }
            float vl = std::sqrt(vx * vx + vy * vy);
            if (vl > 1e-4f) { dirX = vx / vl; dirY = vy / vl; }
            stretch = (sharp < 5.f) ? 2.8f : 1.9f;

            // Hot cream-gold near core transitioning to warm amber further out
            float tCol = smoothstep(0.03f, 0.28f, dGold);
            r = 1.0f;
            g = 0.90f * (1.f - tCol) + 0.50f * tCol;
            b = 0.62f * (1.f - tCol) + 0.12f * tCol;
        } else if (p.kind == KindRedStar || p.kind == KindRedCloud) {
            float dGrey = len3(sub3(p.pos, grey.pos));
            float dGold = len3(sub3(p.pos, gold.pos));
            // Physical capture indicator: star actually entered Gold's gravitational well!
            float captured = smoothstep(0.42f, 0.22f, p.minGoldDist) * smoothstep(0.54f, 0.28f, dGold);
            float effMax = captured > 0.35f ? (p.maxAge * 2.2f) : p.maxAge;
            float ageFrac = clampf(p.age / std::max(0.1f, effMax), 0.f, 1.f);

            // Smooth emergence from nucleus (slightly gentler if behind grey's near-side dust)
            float emerge = smoothstep(0.f, 0.07f, ageFrac) * smoothstep(0.015f, 0.055f, dGrey);
            // Escaping red ejecta cools and dims smoothly as it gets further from Grey;
            // captured red stars remain luminous while orbiting into the golden galaxy!
            float escapeDim = std::exp(-2.55f * dGrey) * (1.f - smoothstep(0.56f, 1.0f, ageFrac));
            float captureDim = (1.f - smoothstep(0.76f, 1.0f, ageFrac)) * 0.92f;
            float dim = escapeDim * (1.f - captured) + std::max(escapeDim, captureDim) * captured;
            alpha *= emerge * dim * bright;

            // Cool from incandescent peach-orange -> fiery crimson -> deep ruby
            float cool = clampf(dGrey * 1.65f + ageFrac * 0.45f, 0.f, 1.f);
            float c1 = smoothstep(0.02f, 0.28f, cool);
            float c2 = smoothstep(0.28f, 0.85f, cool);
            r = 1.00f * (1.f - c2) + 0.55f * c2;
            g = (0.72f * (1.f - c1) + 0.22f * c1) * (1.f - c2) + 0.04f * c2;
            b = (0.42f * (1.f - c1) + 0.09f * c1) * (1.f - c2) + 0.06f * c2;
            // Captured red stars keep a vibrant glowing ruby-crimson hue amidst Gold's stars
            r = r * (1.f - 0.55f * captured) + 1.00f * (0.55f * captured);
            g = g * (1.f - 0.55f * captured) + 0.26f * (0.55f * captured);
            b = b * (1.f - 0.55f * captured) + 0.14f * (0.55f * captured);
            if (p.kind == KindRedStar && p.seed > 0.955f && dGrey < 0.24f) {
                r = 0.82f; g = 0.90f; b = 1.00f;
            }

            // Stretch fiery plasma wisps along their real curved 3D velocity vector!
            float vx = dot3(p.vel, cam.right), vy = dot3(p.vel, cam.down);
            if (portrait) { float t = vx; vx = -vy; vy = t; }
            float vl = std::sqrt(vx * vx + vy * vy);
            if (vl > 1e-4f) { dirX = vx / vl; dirY = vy / vl; }
            stretch = (p.kind == KindRedCloud) ? (1.85f + 0.8f * p.seed) : (1.18f - 0.18f * captured);
        } else {
            // Orbiting / stripped galaxy stars & dust clouds
            const bool sat = (p.kind == KindSatStar || p.kind == KindSatCloud);
            float ageFrac = clampf(p.age / std::max(sat ? 0.05f : 0.5f, p.maxAge), 0.f, 1.f);
            float fade = smoothstep(0.f, p.fadeIn, ageFrac) * (1.f - smoothstep(p.fadeOut, 1.f, ageFrac));
            bool isDust = (p.kind == KindGoldDust || p.kind == KindGreyDust || p.kind == KindSatCloud);
            if (isDust) {
                float pMod = 1.f + dustAmp * std::sin(pulsePhase + p.seed * kTau);
                if (absorb > 0.1f) {
                    // Gently ease dark dust opacity right over the dead center of a core
                    // so individual clouds form lacy lanes rather than punching a round spot.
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
                float shimmer = 0.86f + 0.14f * std::sin(pulsePhase * 1.4f + p.seed * 47.3f);
                alpha *= fade * shimmer * bright;
            }
            if (p.lobe == kLobeDebris) {
                // Debris on near-radial orbits crowds toward the nucleus (density ~ 1/r^2)
                // and would pile up into a white ball; in a real shell galaxy that light
                // is lost in the body's glare, so it shows only outside the body.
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
                alpha *= 1.f + kPulseGlint * beat; // dark dust moves with the stars but does not light up
            }
        }

        alpha *= nearFade;
        if (focus >= 0 && p.home != focus) alpha = 0.f; // portrait previews show one galaxy alone

        c.sprites[i] = { sx, sy, size * persp * camZoom, r, g, b, alpha, sharp, absorb, dirX, dirY, stretch };
        if (isVolumetric(p.kind)) c.scratch.emplace_back(depth, i);
        else c.starOrder.push_back(i);
    }

    // Clouds, dust and glows blend in depth order (smaller depth = farther from the eye)
    std::sort(c.scratch.begin(), c.scratch.end(),
              [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first < b.first; });
    c.cloudOrder.reserve(c.scratch.size());
    for (const auto& e : c.scratch) c.cloudOrder.push_back(e.second);
}
} // namespace

// Size a node's geometry for about quadCount quads. Capacity moves in coarse
// steps so the buffers are not reallocated every frame, yet stay close to what
// this screen actually shows: the whole buffer is uploaded to the GPU each frame.
static void ensureQuadGeometry(QSGGeometryNode* node, int quadCount) {
    constexpr int kStep = 2048;
    QSGGeometry* geo = node->geometry();
    const int have = geo ? geo->vertexCount() / 4 : 0;
    if (geo && have >= quadCount && have <= quadCount + 2 * kStep) return;
    const int want = ((quadCount + kStep / 2) / kStep + 1) * kStep;
    geo = new QSGGeometry(particleAttributeSet(), want * 4, want * 6, QSGGeometry::UnsignedIntType);
    geo->setDrawingMode(QSGGeometry::DrawTriangles);
    geo->setVertexDataPattern(QSGGeometry::StreamPattern);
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
    node->setGeometry(geo); // the node owns it and frees the previous one
    node->setFlag(QSGNode::OwnsGeometry, true);
}

QSGNode* GalaxySimItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
    auto* root = static_cast<SimRootNode*>(oldNode);
    if (!root) {
        root = new SimRootNode();
        root->dustNode = new QSGGeometryNode();
        root->dustNode->setMaterial(new ParticleMaterial());
        root->dustNode->setFlag(QSGNode::OwnsMaterial, true);
        root->starNode = new QSGGeometryNode();
        root->starNode->setMaterial(new ParticleMaterial());
        root->starNode->setFlag(QSGNode::OwnsMaterial, true);
        root->appendChildNode(root->dustNode);
        root->appendChildNode(root->starNode);
    }

    const float W = float(width());
    const float H = float(height());
    if (W < 1.f || H < 1.f) return root;

    SimEngine& sim = activeEngine();
    // Pose captured on the last frame, so the sky shader and the particles agree.
    const CameraPose cam = m_camera;

    // Frame the scene on the canvas: this screen alone, or the whole desktop when
    // spanning. The item then shows its own window onto that canvas.
    const QRectF cv = (m_canvas.width() >= 1.0 && m_canvas.height() >= 1.0) ? m_canvas : QRectF(0, 0, W, H);
    const float CW = float(cv.width());
    const float CH = float(cv.height());
    const float centerX = float(cv.x()) + 0.5f * CW;
    const float centerY = float(cv.y()) + 0.5f * CH;
    const bool portrait = CW < CH;
    const float extentScale = std::min(std::max(CW, CH) / 1.81f, std::min(CW, CH));

    const float pulsePeriod = std::max(5.f, float(m_pulseSeconds));
    const float dustAmp = float(m_dustStrength) * 0.14f;
    const float bright = float(m_brightness);

    // The sound to answer: the speakers when live, a made-up one at a fixed time.
    const float audio = float(m_audioReaction);
    const galaxy::AudioPulse* pulse = m_sampleTime >= 0.0 ? m_localPulse.get() : &galaxy::AudioPulse::live();
    if (pulse && (audio <= 0.f || pulse->idle())) pulse = nullptr;
    const uint64_t pulseSerial = pulse ? pulse->serial() : 0;

    // Project once per frame; the other screens reuse it.
    SpriteCache& c = spriteCache();
    if (!c.valid || c.engineId != sim.id() || c.serial != sim.serial() || !samePose(c.cam, cam)
        || c.pulsePeriod != pulsePeriod || c.dustAmp != dustAmp || c.bright != bright || c.portrait != portrait
        || c.pulse != pulse || c.pulseSerial != pulseSerial || (pulse && c.audio != audio)) {
        buildSprites(c, sim, cam, pulsePeriod, dustAmp, bright, portrait, pulse, audio);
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

    // Only sprites that can touch this screen are sent to the GPU.
    static std::vector<ParticleVertex> scratch; // paint calls never overlap: the GUI thread is held during each
    auto fill = [&](QSGGeometryNode* node, const std::vector<int>& order) {
        scratch.resize(order.size() * 4);
        int n = 0;
        for (int idx : order) {
            const Sprite& sp = c.sprites[idx];
            if (sp.a <= 0.0005f) continue;
            const float px = centerX + sp.sx * extentScale;
            const float py = centerY + sp.sy * extentScale;
            const float minPx = (sp.sharp > 6.f) ? 1.80f : 3.0f;
            const float pxR = std::max(sp.size * extentScale, minPx);
            const float reach = pxR * sp.stretch;
            if (px < -reach || px > W + reach || py < -reach || py > H + reach) continue;
            const float dx = -sp.dirY * pxR, dy = sp.dirX * pxR;
            const float ex = sp.dirX * reach, ey = sp.dirY * reach;
            ParticleVertex* q = scratch.data() + n * 4;
            q[0] = { px - dx - ex, py - dy - ey, -1.f, -1.f, sp.r, sp.g, sp.b, sp.a, sp.sharp, sp.absorb };
            q[1] = { px + dx - ex, py + dy - ey,  1.f, -1.f, sp.r, sp.g, sp.b, sp.a, sp.sharp, sp.absorb };
            q[2] = { px - dx + ex, py - dy + ey, -1.f,  1.f, sp.r, sp.g, sp.b, sp.a, sp.sharp, sp.absorb };
            q[3] = { px + dx + ex, py + dy + ey,  1.f,  1.f, sp.r, sp.g, sp.b, sp.a, sp.sharp, sp.absorb };
            ++n;
        }
        ensureQuadGeometry(node, n);
        auto* out = static_cast<ParticleVertex*>(node->geometry()->vertexData());
        const int total = node->geometry()->vertexCount();
        std::memcpy(static_cast<void*>(out), scratch.data(), size_t(n) * 4 * sizeof(ParticleVertex));
        // Unused quads collapse to zero area
        std::memset(static_cast<void*>(out + n * 4), 0, size_t(total - n * 4) * sizeof(ParticleVertex));
        node->markDirty(QSGNode::DirtyGeometry);
    };
    fill(root->dustNode, c.cloudOrder);
    fill(root->starNode, c.starOrder);

    // Window nebulae, in front of the galaxies. Drift follows the simulation's
    // clock, so it stops with it; the sound brightens it a little.
    if (m_windowNebula > 0.0 && !m_windows.empty()) {
        const float level = pulse ? audio * pulse->level() : 0.f;
        nebula::Frame frame;
        frame.time = sim.animTime();
        frame.glow = float(m_windowNebula) * bright * (1.f + kNebulaGlow * level);
        frame.dust = std::min(1.5f, float(m_windowNebula));
        frame.swell = kNebulaSwell * level;
        const bool changed = m_windowsDirty || root->nebulaW != W || root->nebulaH != H;
        QSGGeometryNode* node = nebula::update(root->nebulaNode, window(), m_windows, W, H, changed, frame);
        if (node && !root->nebulaNode) root->appendChildNode(node);
        root->nebulaNode = node; // null: nothing to draw, and the old node is gone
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
