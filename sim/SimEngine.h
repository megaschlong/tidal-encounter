// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <vector>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

constexpr int kMainGalaxies = 2;   // the golden primary and its white companion
constexpr int kSatellites   = 16;  // lighter galaxies on eccentric orbits around the pair (one rides another)
constexpr int kGalaxies     = kMainGalaxies + kSatellites;
constexpr int kMainGlows    = 12;  // nucleus glow layers of the main pair (6 each)

struct GalaxyBody {
    Vec3 pos;          // 3D position in scene space
    Vec3 vel;          // 3D velocity in scene units / sim-second
    Vec3 angMomDir;    // Unit spin angular momentum direction L_hat
    Vec3 normal;       // Live wobbling disc symmetry axis n_hat
    Vec3 basisU;       // Orthonormal disc basis vector U (rotates with pattern)
    Vec3 basisV;       // Orthonormal disc basis vector V = normal x U
    float massBulge;
    float massDisc;
    float bulgeScale;  // Plummer b
    float discA;       // Miyamoto-Nagai radial scale a
    float discC;       // Miyamoto-Nagai vertical scale c
    float discRadius;  // Nominal outer disc radius
    float wobbleOmega; // Euler torque-free precession angular speed
    float torqueGain;  // Gravitational quadrupole tidal torque coupling
    float patternAngle;// Rotating spiral potential phase
    float patternOmega;
    float clock = 0.f; // Local elapsed sim time (drives orbiting star-forming clumps)
};

// Observer orbiting the barycentre. right/down/back are the world-space screen
// axes: +x on screen, +y on screen, and the direction from the target to the eye.
struct CameraPose {
    Vec3 target;
    Vec3 right;
    Vec3 down;
    Vec3 back;
    float distance = 0.f;
    float zoom = 1.f;   // magnification at the target's distance
};

enum ParticleKind : uint8_t {
    KindGoldStar = 0,
    KindGoldDust = 1,
    KindGreyStar = 2,
    KindGreyDust = 3,
    KindRedStar  = 4,
    KindRedCloud = 5,
    KindGoldJet  = 6,
    KindCoreGlow = 7,
    KindSatStar  = 8,  // star of a satellite galaxy
    KindSatCloud = 9,  // gas or dust cloud of a satellite galaxy
};

struct SimParticle {
    Vec3 pos;
    Vec3 vel;
    float age;
    float maxAge;
    float size;
    float baseAlpha;
    float seed;
    float r, g, b;
    float absorb;      // 0 = pure additive emission, >0 = absorbing dark dust
    float sharpness;   // fragment Gaussian sharpness
    float minGoldDist; // tracks closest approach to Gold for red-star capture glow
    float fadeIn = 0.05f;  // fraction of the lifetime spent fading in
    float fadeOut = 0.90f; // fraction of the lifetime after which it fades out
    float aux = 0.f;       // glow layers: offset along the host's bar
    uint8_t kind;
    uint8_t home;      // index of the galaxy it belongs to (0 = Gold, 1 = Grey, 2+ = satellites)
    uint8_t pop = 0;   // satellites: which stellar population of the host it was born into
    int8_t  lobe;      // -1 or +1 for bipolar ejecta/jet; kLobeDebris for a satellite's shell debris
};

// Satellite stars and clouds that are debris of a swallowed dwarf (Fornax A's shells).
constexpr int8_t kLobeDebris = 2;

class SimEngine {
public:
    SimEngine();

    void reset(uint32_t seed = 42u);
    // speed scales everything that moves: 1 is the default pace, 0 freezes the
    // scene, 4 is four times as fast.
    void step(float realDt, float speed, float cameraOrbitMinutes);
    void advanceToTime(double targetRealSeconds, float speed, float cameraOrbitMinutes);

    const GalaxyBody& galaxy(int i) const { return m_gal[i]; }
    static const char* galaxyName(int i);
    // Changes whenever the particles or the camera move; lets screens share one projection.
    uint64_t serial() const { return m_serial; }
    uint64_t id() const { return m_id; } // unique per engine instance
    // Preview only: aim the camera at one galaxy from close up (-1 = normal view).
    int focusGalaxy() const { return m_focus; }
    void setFocusGalaxy(int i, float zoom) { m_focus = i; m_focusZoom = zoom; ++m_serial; }
    const std::vector<SimParticle>& particles() const { return m_particles; }
    double simTime() const { return m_simTime; }
    double realTime() const { return m_realTime; }
    // Wall-clock time scaled by speed; drives the dust pulse and star shimmer.
    double animTime() const { return m_animTime; }
    // Mass-weighted centre of the two galaxies: the point the camera looks at.
    Vec3 barycenter() const;
    // Eye on an inclined circular orbit around the barycentre, always facing it.
    CameraPose camera() const;

    // Shared singleton for live multi-monitor Plasma desktops so all screens
    // share one synchronized physics simulation with zero duplicate CPU work.
    static SimEngine& sharedLive();

private:
    GalaxyBody m_gal[kGalaxies];
    int m_firstSat = 0;    // first satellite particle
    int m_firstGlow = 0;   // first core-glow particle (main pair, then satellites)
    uint64_t m_serial = 0;
    uint64_t m_id = 0;
    int m_focus = -1;
    float m_focusZoom = 1.f;
    std::vector<SimParticle> m_particles;
    double m_simTime = 0.0;
    double m_realTime = 0.0;
    double m_animTime = 0.0;
    double m_camAngle = 0.0; // orbital phase of the camera around the barycentre
    uint32_t m_rng = 0x12345678u;

    float rand01();
    float randSigned();
    void updateBases(GalaxyBody& g);
    void stepBodies(float dt);
    Vec3 gravityFrom(const GalaxyBody& g, const Vec3& p, float& outPot) const;
    Vec3 totalGravity(const Vec3& p, float& pot0, float& pot1) const;
    float circularSpeed(const GalaxyBody& g, float r) const;

    void spawnGoldStar(SimParticle& p, bool initial);
    void spawnGoldDust(SimParticle& p, bool initial);
    void spawnGreyStar(SimParticle& p, bool initial);
    void spawnGreyDust(SimParticle& p, bool initial);
    void spawnRedEjecta(SimParticle& p, bool isCloud, bool initial);
    void spawnGoldJet(SimParticle& p, bool initial);
    void updateCoreGlows();

    // Satellites (Satellites.cpp)
    int  satelliteParticleCount() const;
    int  satelliteGlowCount() const;
    void initSatellites();
    void spawnSatelliteParticles(int first);
    void initSatelliteGlows(int first);
    void spawnSat(SimParticle& p, bool initial);
    void stepSatellites(float dt);
    void updateSatelliteGlows();
    void stepPhysicsSubstep(float dt);
};
