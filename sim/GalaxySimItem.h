// SPDX-License-Identifier: MIT
#pragma once
#include <QQuickItem>
#include <QTimer>
#include <QElapsedTimer>
#include <QMatrix4x4>
#include <memory>
#include "SimEngine.h"
#include "AudioPulse.h"
#include "WindowNebula.h"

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
    // World-space screen axes of the camera (columns: right, down, back) and its
    // focal length in scene units, so the sky behind the particles shares the view.
    // How strongly the galaxies pulse to the sound the computer is playing: 0 is
    // off (and nothing listens), 1 is the default, 2 is twice as strong. Shared
    // by every screen.
    Q_PROPERTY(qreal audioReaction READ audioReaction WRITE setAudioReaction NOTIFY audioReactionChanged)
    // Preview only: with a fixed sampleTime, answer a made-up moving spectrum
    // instead of listening. The value sets how fast it moves (120 is a normal
    // pace, 0 = no sound).
    Q_PROPERTY(qreal audioTestBpm READ audioTestBpm WRITE setAudioTestBpm NOTIFY audioTestBpmChanged)
    // Preview only: frame one galaxy from close up (0-15, see SimEngine::galaxyName; -1 = off).
    Q_PROPERTY(int focusGalaxy READ focusGalaxy WRITE setFocusGalaxy NOTIFY focusGalaxyChanged)
    Q_PROPERTY(qreal focusZoom READ focusZoom WRITE setFocusZoom NOTIFY focusGalaxyChanged)
    // Window nebulae (see WindowNebula.h): the windows in front of this screen,
    // as a list of maps with x, y, width, height (item pixels, frame geometry),
    // active, stack (stacking order) and id; and how strongly to draw their gas
    // (0 is off, 1 the default, 2 twice as bright).
    Q_PROPERTY(QVariantList windows READ windows WRITE setWindows NOTIFY windowsChanged)
    Q_PROPERTY(qreal windowNebula READ windowNebula WRITE setWindowNebula NOTIFY windowNebulaChanged)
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

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override;
    void componentComplete() override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    void updateTimerState();
    void refreshCamera();
    SimEngine& activeEngine();

    // Shared settings: every screen draws the same simulation, so speed, camera
    // orbit, spanning and the audio reaction must agree across screens. Whichever screen's settings
    // change last wins; the others adopt the values and emit their change
    // signals so QML can write them back to that screen's config.
    void publishShared();
    void adoptShared(qreal speed, qreal cameraOrbitMinutes, bool span, qreal audioReaction);
    void resampleIfFixed();
    void syncLocalPulse();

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
    bool  m_windowsDirty = true;  // the nebula quads need rebuilding (GUI thread writes, paint reads while it is held)

    std::unique_ptr<SimEngine> m_localSim;
    std::unique_ptr<galaxy::AudioPulse> m_localPulse; // made-up sound for fixed-time renders
};
