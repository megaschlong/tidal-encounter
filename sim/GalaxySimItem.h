// SPDX-License-Identifier: MIT
#pragma once
#include <QQuickItem>
#include <QTimer>
#include <QElapsedTimer>
#include <QMatrix4x4>
#include <QPointer>
#include <memory>
#include <vector>
#include "SimEngine.h"
#include "AudioPulse.h"
#include "WindowNebula.h"

// Star look settings (see the softDiscStars etc. properties below).
struct StarLook {
    double softDiscs = 0.0, gas = 1.0, count = 1.0, bright = 0.04;
    bool operator==(const StarLook& o) const {
        return softDiscs == o.softDiscs && gas == o.gas && count == o.count && bright == o.bright;
    }
    bool operator!=(const StarLook& o) const { return !(*this == o); }
};

class GalaxySimItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    // Pace of everything that moves: 0 freezes the scene, 1 is the default, 4 is
    // four times as fast. Shared by every screen (see "Shared settings" below).
    Q_PROPERTY(qreal speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(qreal pulseSeconds READ pulseSeconds WRITE setPulseSeconds NOTIFY pulseSecondsChanged)
    Q_PROPERTY(qreal dustStrength READ dustStrength WRITE setDustStrength NOTIFY dustStrengthChanged)
    Q_PROPERTY(qreal brightness READ brightness WRITE setBrightness NOTIFY brightnessChanged)
    Q_PROPERTY(int frameRate READ frameRate WRITE setFrameRate NOTIFY frameRateChanged)
    Q_PROPERTY(qreal sampleTime READ sampleTime WRITE setSampleTime NOTIFY sampleTimeChanged)
    // Minutes for the camera to circle the barycentre once; 0 holds it still.
    Q_PROPERTY(qreal cameraOrbitMinutes READ cameraOrbitMinutes WRITE setCameraOrbitMinutes NOTIFY cameraOrbitMinutesChanged)
    // Whether the scene spans the whole desktop instead of repeating per screen.
    // The item only reports it; QML turns it into `canvas`.
    Q_PROPERTY(bool span READ span WRITE setSpan NOTIFY spanChanged)
    // The full picture's rectangle in this item's coordinates. When the scene spans
    // several screens it is larger than the item and offset by the screen's
    // position; an empty rect means "just this item".
    Q_PROPERTY(QRectF canvas READ canvas WRITE setCanvas NOTIFY canvasChanged)
    // How strongly the galaxies pulse to the sound the computer is playing: 0 is
    // off (and nothing listens), 1 is the default, 2 is twice as strong. Shared
    // by every screen.
    Q_PROPERTY(qreal audioReaction READ audioReaction WRITE setAudioReaction NOTIFY audioReactionChanged)
    // Preview only: with a fixed sampleTime, answer a made-up moving spectrum
    // instead of listening. The value sets how fast it moves (120 is a normal
    // pace, 0 = no sound).
    Q_PROPERTY(qreal audioTestBpm READ audioTestBpm WRITE setAudioTestBpm NOTIFY audioTestBpmChanged)
    // Preview only: frame one galaxy from close up (0-17, see SimEngine::galaxyName; -1 = off).
    Q_PROPERTY(int focusGalaxy READ focusGalaxy WRITE setFocusGalaxy NOTIFY focusGalaxyChanged)
    Q_PROPERTY(qreal focusZoom READ focusZoom WRITE setFocusZoom NOTIFY focusGalaxyChanged)
    // Window nebulae (see WindowNebula.h): the windows in front of this screen,
    // as a list of maps with x, y, width, height (item pixels, frame geometry),
    // active, stack (stacking order) and id; and how strongly to draw their gas
    // (0 is off, 1 the default, 2 twice as bright).
    Q_PROPERTY(QVariantList windows READ windows WRITE setWindows NOTIFY windowsChanged)
    Q_PROPERTY(qreal windowNebula READ windowNebula WRITE setWindowNebula NOTIFY windowNebulaChanged)
    // Optional: pause animation across all screens while another user process is
    // actively running a heavy 3D-accelerated game on the GPU.
    Q_PROPERTY(bool pauseForGames READ pauseForGames WRITE setPauseForGames NOTIFY pauseForGamesChanged)
    // How the stars are drawn (shared by every screen; the defaults are the
    // one-pixel look). softDiscStars: share of star particles drawn as the old
    // soft discs instead of one-pixel stars (0-1, default 0). gasGlow: how much of
    // the glowing gas stays smooth haze (0-2: 0 no haze, 1 the default, 2 the full
    // old haze with no gas stars). starCount: number of one-pixel stars, galaxy and
    // background (0.25-2, default 1). brightStars: share of stars picked to be
    // bright, the rest dimmed to keep the total light (0-0.5, default 0.04).
    Q_PROPERTY(qreal softDiscStars READ softDiscStars WRITE setSoftDiscStars NOTIFY starLookChanged)
    Q_PROPERTY(qreal gasGlow READ gasGlow WRITE setGasGlow NOTIFY starLookChanged)
    Q_PROPERTY(qreal starCount READ starCount WRITE setStarCount NOTIFY starLookChanged)
    Q_PROPERTY(qreal brightStars READ brightStars WRITE setBrightStars NOTIFY starLookChanged)
    // Which visual layer this item renders:
    //   0 = All (standalone/legacy: clouds + knots/jets + stars + window nebulae)
    //   1 = Sky (fast baked haze + far galaxies + GPU vertex-pull sky stars)
    //   2 = Clouds (volumetric gas, dark dust & core glows — suitable for half-res layer)
    //   3 = Foreground (knots/jets + GPU vertex-pull 1px stars + window nebulae at native res)
    Q_PROPERTY(int renderLayer READ renderLayer WRITE setRenderLayer NOTIFY renderLayerChanged)
    // Optional primary GalaxySimItem to mirror (for split sky/clouds slave items
    // so they share the exact simulation, camera and settings without duplicating work).
    Q_PROPERTY(GalaxySimItem* source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(QMatrix4x4 cameraBasis READ cameraBasis NOTIFY cameraChanged)
    Q_PROPERTY(qreal focalLength READ focalLength NOTIFY cameraChanged)

public:
    explicit GalaxySimItem(QQuickItem* parent = nullptr);
    ~GalaxySimItem() override;

    bool running() const { return m_running; }
    void setRunning(bool v);

    qreal speed() const { return m_speed; }
    void setSpeed(qreal v);

    qreal pulseSeconds() const { return m_pulseSeconds; }
    void setPulseSeconds(qreal v);

    qreal dustStrength() const { return m_dustStrength; }
    void setDustStrength(qreal v);

    qreal brightness() const { return m_brightness; }
    void setBrightness(qreal v);

    int frameRate() const { return m_frameRate; }
    void setFrameRate(int v);

    qreal sampleTime() const { return m_sampleTime; }
    void setSampleTime(qreal v);

    qreal cameraOrbitMinutes() const { return m_cameraOrbitMinutes; }
    void setCameraOrbitMinutes(qreal v);

    bool span() const { return m_span; }
    void setSpan(bool v);

    QRectF canvas() const { return m_canvas; }
    void setCanvas(const QRectF& v);

    int focusGalaxy() const { return m_focusGalaxy; }
    void setFocusGalaxy(int v);
    qreal focusZoom() const { return m_focusZoom; }
    void setFocusZoom(qreal v);

    qreal audioReaction() const { return m_audioReaction; }
    void setAudioReaction(qreal v);
    qreal audioTestBpm() const { return m_audioTestBpm; }
    void setAudioTestBpm(qreal v);
    QVariantList windows() const { return m_windowList; }
    void setWindows(const QVariantList& v);
    qreal windowNebula() const { return m_windowNebula; }
    void setWindowNebula(qreal v);

    bool pauseForGames() const { return m_pauseForGames; }
    void setPauseForGames(bool v);

    qreal softDiscStars() const { return m_look.softDiscs; }
    void setSoftDiscStars(qreal v);
    qreal gasGlow() const { return m_look.gas; }
    void setGasGlow(qreal v);
    qreal starCount() const { return m_look.count; }
    void setStarCount(qreal v);
    qreal brightStars() const { return m_look.bright; }
    void setBrightStars(qreal v);

    int renderLayer() const { return m_renderLayer; }
    void setRenderLayer(int v);

    GalaxySimItem* source() const { return m_source.data(); }
    void setSource(GalaxySimItem* v);

    // One line on what the wallpaper is hearing, for the self-check snapshot.
    Q_INVOKABLE QString audioState() const;

    // True while this screen wants the shared simulation stepped and redrawn.
    bool wantsFrames() const;
    int frameIntervalMs() const;
    // Called by the shared frame driver after it has stepped the live simulation.
    void liveFrame();

    QMatrix4x4 cameraBasis() const;
    qreal focalLength() const;

signals:
    void runningChanged();
    void speedChanged();
    void spanChanged();
    void canvasChanged();
    void pulseSecondsChanged();
    void dustStrengthChanged();
    void brightnessChanged();
    void frameRateChanged();
    void sampleTimeChanged();
    void cameraOrbitMinutesChanged();
    void cameraChanged();
    void focusGalaxyChanged();
    void audioReactionChanged();
    void audioTestBpmChanged();
    void windowsChanged();
    void windowNebulaChanged();
    void pauseForGamesChanged();
    void starLookChanged();
    void renderLayerChanged();
    void sourceChanged();
    void frameUpdated();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override;
    void componentComplete() override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    void updateTimerState();
    void refreshCamera();
    SimEngine& activeEngine();
    void triggerUpdate();

    void publishShared();
    void adoptShared(qreal speed, qreal cameraOrbitMinutes, bool span, qreal audioReaction, const StarLook& look);
    void setLook(StarLook look);
    void resampleIfFixed();
    void syncLocalPulse();
    void checkDeviceScale();

    bool  m_running = true;
    qreal m_speed = 1.0;
    bool  m_span = false;
    QRectF m_canvas;
    qreal m_pulseSeconds = 26.0;
    qreal m_dustStrength = 1.0;
    qreal m_brightness = 1.0;
    int   m_frameRate = 30;
    qreal m_sampleTime = -1.0;
    qreal m_cameraOrbitMinutes = 20.0;
    int   m_focusGalaxy = -1;
    qreal m_focusZoom = 4.0;
    qreal m_audioReaction = 1.0;
    qreal m_audioTestBpm = 0.0;
    CameraPose m_camera;
    QVariantList m_windowList;
    std::vector<nebula::Window> m_windows;
    qreal m_windowNebula = 0.0;
    bool  m_pauseForGames = false;
    StarLook m_look;
    int   m_renderLayer = 0;
    QPointer<GalaxySimItem> m_source;
    QMetaObject::Connection m_sourceConn;
    QMetaObject::Connection m_animatingConnection;
    QPointF m_deviceScale;
    bool  m_windowsDirty = true;

    std::unique_ptr<SimEngine> m_localSim;
    std::unique_ptr<galaxy::AudioPulse> m_localPulse;
};
