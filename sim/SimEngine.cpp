// SPDX-License-Identifier: MIT
#include "SimEngine.h"
#include "VecMath.h"
#include <algorithm>
#include <cmath>

namespace {
// Particle counts (total = 31,412 real 3D simulated particles)
constexpr int kGoldStars = 12800;
constexpr int kGoldDust  = 2600;
constexpr int kGreyStars = 7600;
constexpr int kGreyDust  = 1800;
constexpr int kRedStars  = 3500;
constexpr int kRedClouds = 1400;
constexpr int kGoldJet   = 950;
constexpr int kCoreGlows = kMainGlows;

// Camera orbit around the barycentre: radius and tilt of the orbit plane away
// from the scene's horizontal (x-z) plane, so the view also rises and dips.
constexpr float kCamDistance    = 2.75f;
constexpr float kCamInclination = 0.28f; // ~16 degrees
constexpr float kCamZoom        = 1.08f; // magnification at the barycentre's distance
} // namespace

SimEngine::SimEngine() {
    static uint64_t nextId = 0;
    m_id = ++nextId;
    reset(42u);
}

SimEngine& SimEngine::sharedLive() {
    static SimEngine instance;
    return instance;
}

float SimEngine::rand01() {
    // xorshift32
    uint32_t x = m_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_rng = x;
    return float(x & 0x00FFFFFFu) * (1.f / 16777216.f);
}

float SimEngine::randSigned() {
    return rand01() * 2.f - 1.f;
}

void SimEngine::updateBases(GalaxyBody& g) {
    g.normal = normalize(g.normal);
    // Keep basisU orthogonal to normal via Gram-Schmidt so rotation stays smooth
    Vec3 u = g.basisU - g.normal * dot(g.basisU, g.normal);
    if (lenSq(u) < 1e-5f) {
        Vec3 ref = std::fabs(g.normal.x) < 0.8f ? Vec3{1.f, 0.f, 0.f} : Vec3{0.f, 1.f, 0.f};
        u = cross(g.normal, ref);
    }
    g.basisU = normalize(u);
    g.basisV = normalize(cross(g.normal, g.basisU));
}

float SimEngine::circularSpeed(const GalaxyBody& g, float r) const {
    float r2 = r * r;
    float dB = r2 + g.bulgeScale * g.bulgeScale;
    float fB = kG * g.massBulge * r / (dB * std::sqrt(dB));
    float B0 = g.discA + g.discC;
    float dD = r2 + B0 * B0;
    float fD = kG * g.massDisc * r / (dD * std::sqrt(dD));
    return std::sqrt(std::max(0.f, r * (fB + fD)));
}

void SimEngine::reset(uint32_t seed) {
    ++m_serial;
    m_rng = seed ? seed : 1u;
    m_simTime = 0.0;
    m_realTime = 0.0;
    m_animTime = 0.0;

    // Galaxy 0: Golden Primary (mass 2.0)
    GalaxyBody& gold = m_gal[0];
    gold.massBulge    = 0.72f;
    gold.massDisc     = 1.28f;
    gold.bulgeScale   = 0.078f;
    gold.discA        = 0.165f;
    gold.discC        = 0.028f;
    gold.discRadius   = 0.42f;
    gold.wobbleOmega  = 0.68f;   // fluid adiabatic 3D Euler precession/wobble
    gold.torqueGain   = 0.52f;
    gold.patternAngle = 0.f;
    gold.patternOmega = 1.45f;

    // Galaxy 1: Grey Companion (mass 1.0)
    GalaxyBody& grey = m_gal[1];
    grey.massBulge    = 0.34f;
    grey.massDisc     = 0.66f;
    grey.bulgeScale   = 0.056f;
    grey.discA        = 0.115f;
    grey.discC        = 0.022f;
    grey.discRadius   = 0.29f;
    grey.wobbleOmega  = 0.92f;   // livelier 3D wobble on the lighter companion
    grey.torqueGain   = 0.95f;
    grey.patternAngle = 0.f;
    grey.patternOmega = 2.05f;

    // Real 3D eccentric inclined 2-body orbit around center of mass (a=0.61, e=0.34)
    const float totalMass = (gold.massBulge + gold.massDisc) + (grey.massBulge + grey.massDisc);
    const float aOrb = 0.61f;
    const float ecc  = 0.34f;
    const float rApo = aOrb * (1.f + ecc); // ~0.817
    const float vApo = std::sqrt(kG * totalMass * (1.f - ecc) / (aOrb * (1.f + ecc)));

    // Wide horizontal sweep with rich Z depth (keeps both galaxies cleanly framed
    // inside 16:9, ultrawide, and portrait viewports throughout the full orbit!)
    Vec3 orbU = normalize(Vec3{ 0.95f, -0.22f,  0.22f});
    Vec3 orbV = normalize(Vec3{ 0.18f,  0.46f, -0.87f});
    orbV = normalize(orbV - orbU * dot(orbV, orbU));

    Vec3 relPos = orbU * rApo;
    Vec3 relVel = orbV * vApo;

    const float m0 = gold.massBulge + gold.massDisc;
    const float m1 = grey.massBulge + grey.massDisc;
    gold.pos = relPos * (-m1 / totalMass);
    gold.vel = relVel * (-m1 / totalMass);
    grey.pos = relPos * ( m0 / totalMass);
    grey.vel = relVel * ( m0 / totalMass);

    // Initial spin angular momentum directions & real Euler nutation offsets:
    // Gold tilts ~28 deg around L; Grey tilts ~36 deg around L!
    gold.angMomDir = normalize(Vec3{ 0.34f, -0.79f,  0.51f});
    gold.normal    = normalize(rotateAround(gold.angMomDir, normalize(Vec3{0.2f, 0.5f, 0.8f}), 0.49f));
    gold.basisU    = Vec3{1.f, 0.f, 0.f};
    updateBases(gold);

    grey.angMomDir = normalize(Vec3{-0.44f, -0.78f, -0.44f});
    grey.normal    = normalize(rotateAround(grey.angMomDir, normalize(Vec3{-0.4f, 0.3f, 0.85f}), 0.63f));
    grey.basisU    = Vec3{1.f, 0.f, 0.f};
    updateBases(grey);

    m_camAngle = 0.0;

    // Allocate & spawn all simulated 3D particles
    initSatellites();
    const int mainDyn = kGoldStars + kGoldDust + kGreyStars + kGreyDust + kRedStars + kRedClouds + kGoldJet;
    m_firstSat  = mainDyn;
    m_firstGlow = mainDyn + satelliteParticleCount();
    const int total = m_firstGlow + kCoreGlows + satelliteGlowCount();
    m_particles.clear();
    m_particles.resize(total);

    int idx = 0;
    for (int i = 0; i < kGoldStars; ++i) spawnGoldStar(m_particles[idx++], true);
    for (int i = 0; i < kGoldDust;  ++i) spawnGoldDust(m_particles[idx++], true);
    for (int i = 0; i < kGreyStars; ++i) spawnGreyStar(m_particles[idx++], true);
    for (int i = 0; i < kGreyDust;  ++i) spawnGreyDust(m_particles[idx++], true);
    for (int i = 0; i < kRedStars;  ++i) spawnRedEjecta(m_particles[idx++], false, true);
    for (int i = 0; i < kRedClouds; ++i) spawnRedEjecta(m_particles[idx++], true, true);
    for (int i = 0; i < kGoldJet;   ++i) spawnGoldJet(m_particles[idx++], true);
    spawnSatelliteParticles(m_firstSat);
    idx = m_firstGlow;
    for (int i = 0; i < kCoreGlows; ++i) {
        SimParticle& c = m_particles[idx++];
        c.kind = KindCoreGlow;
        c.home = uint8_t(i >= (kCoreGlows / 2) ? 1 : 0);
        c.seed = float(i % (kCoreGlows / 2));
    }
    initSatelliteGlows(m_firstGlow + kCoreGlows);
    updateCoreGlows();

    // Real physics warm-up (~3.6 sim-seconds = ~36 real seconds) so the very first
    // displayed frame already has genuine tidal bridges, spiral arms, and curved
    // red ejecta plumes evolved by real 3D gravity!
    const int warmupSteps = 180;
    const float warmDt = 0.02f;
    for (int s = 0; s < warmupSteps; ++s) {
        stepPhysicsSubstep(warmDt);
    }
    m_simTime = 0.0;
    m_realTime = 0.0;
    m_animTime = 0.0;
}

void SimEngine::spawnGoldStar(SimParticle& p, bool initial) {
    const GalaxyBody& g = m_gal[0];
    float u1 = rand01(), u2 = rand01(), u3 = rand01(), u4 = rand01();

    // Realistic bulge + double-ring + outer disc radial profile
    float r;
    if (u1 < 0.24f) {
        r = 0.025f + 0.16f * std::pow(u2, 0.85f);
    } else if (u1 < 0.78f) {
        float ringR = (u3 < 0.48f) ? 0.215f : 0.305f;
        r = clampf(ringR + (u2 - 0.5f) * 0.075f + (u4 - 0.5f) * 0.03f, 0.13f, 0.37f);
    } else {
        // Outer rim stars that naturally participate in tidal stripping with Grey
        r = 0.32f + 0.125f * std::pow(u2, 0.9f);
    }

    float angle = rand01() * kTau;
    // Slight initial 2-arm spiral density wave bias
    angle -= 0.22f * std::sin(2.f * angle - 5.2f * std::log(r + 0.08f));

    float thickness = 0.006f + 0.024f * std::exp(-r * 6.5f);
    float zOff = (randSigned() + randSigned()) * 0.5f * thickness;

    Vec3 radDir = g.basisU * std::cos(angle) + g.basisV * std::sin(angle);
    // Prograde clockwise spin around normal
    Vec3 tanDir = g.basisU * (-std::sin(angle)) + g.basisV * std::cos(angle);

    float vc = circularSpeed(g, r);
    // Include subtle realistic velocity dispersion
    Vec3 relPos = radDir * r + g.normal * zOff;
    Vec3 relVel = tanDir * (vc * (0.97f + 0.06f * rand01()))
                + radDir * (vc * 0.035f * randSigned())
                + g.normal * (vc * 0.025f * randSigned());

    p.pos = g.pos + relPos;
    p.vel = g.vel + relVel;
    p.kind = KindGoldStar;
    p.home = 0;
    p.lobe = 0;
    p.seed = rand01();
    p.age = initial ? rand01() * 12.f : 0.f;
    p.maxAge = 28.f + 22.f * rand01();
    p.minGoldDist = r;

    float rare = std::pow(rand01(), 13.f);
    p.size = 0.00125f + 0.00135f * std::pow(rand01(), 3.f) + 0.0023f * rare;
    p.baseAlpha = 0.22f + 0.36f * std::pow(rand01(), 2.1f) + 0.42f * rare;
    p.sharpness = 9.5f;
    p.absorb = 0.f;

    Vec3 col = mix3({1.00f, 0.66f, 0.20f}, {1.00f, 0.94f, 0.76f}, u3);
    col = mix3(col, {0.95f, 0.46f, 0.11f}, 0.25f * (1.f - u3) * (1.f - u3));
    p.r = col.x; p.g = col.y; p.b = col.z;
}

void SimEngine::spawnGoldDust(SimParticle& p, bool initial) {
    const GalaxyBody& g = m_gal[0];
    float u1 = rand01(), u2 = rand01(), u3 = rand01();

    float r;
    if (u1 < 0.26f) {
        r = 0.035f + 0.16f * std::pow(u2, 0.85f);
    } else if (u1 < 0.84f) {
        float ringR = (u3 < 0.50f) ? 0.215f : 0.305f;
        r = clampf(ringR + (u2 - 0.5f) * 0.085f, 0.12f, 0.38f);
    } else {
        r = 0.33f + 0.11f * u2;
    }

    float angle = rand01() * kTau;
    bool darkLane = (rand01() < 0.30f && r > 0.11f && r < 0.35f);
    if (darkLane) {
        // Dark dust settles slightly along spiral troughs
        angle += 0.24f * std::sin(2.f * angle - 5.2f * std::log(r + 0.08f));
    } else {
        angle -= 0.24f * std::sin(2.f * angle - 5.2f * std::log(r + 0.08f));
    }

    float zOff = randSigned() * (darkLane ? 0.008f : 0.015f);
    Vec3 radDir = g.basisU * std::cos(angle) + g.basisV * std::sin(angle);
    Vec3 tanDir = g.basisU * (-std::sin(angle)) + g.basisV * std::cos(angle);
    float vc = circularSpeed(g, r);

    p.pos = g.pos + radDir * r + g.normal * zOff;
    p.vel = g.vel + tanDir * vc;
    p.kind = KindGoldDust;
    p.home = 0;
    p.lobe = 0;
    p.seed = rand01();
    p.age = initial ? rand01() * 14.f : 0.f;
    p.maxAge = 34.f + 22.f * rand01();
    p.minGoldDist = r;
    p.sharpness = 3.2f;

    if (darkLane) {
        // Real 3D absorbing warm-umber foreground dust filament (fine, never blocky)
        p.size = 0.012f + 0.011f * rand01();
        p.baseAlpha = 0.14f + 0.10f * rand01();
        p.absorb = 0.68f;
        p.r = 0.10f; p.g = 0.045f; p.b = 0.012f;
    } else {
        // Fine velvety glowing golden-amber nebular gas cloud
        p.size = 0.014f + 0.015f * rand01();
        p.baseAlpha = (0.024f + 0.024f * rand01()) * (1.f - 0.35f * smoothstep(0.26f, 0.43f, r));
        p.absorb = 0.f;
        Vec3 col = mix3({1.00f, 0.78f, 0.32f}, {0.84f, 0.44f, 0.09f}, smoothstep(0.08f, 0.38f, r));
        p.r = col.x; p.g = col.y; p.b = col.z;
    }
}

void SimEngine::spawnGreyStar(SimParticle& p, bool initial) {
    const GalaxyBody& g = m_gal[1];
    float u1 = rand01(), u2 = rand01(), u3 = rand01();

    float r = 0.022f + 0.285f * std::pow(u1, 0.78f);
    float angle = rand01() * kTau;
    // Concentrate along two trailing silver-blue spiral arms
    angle -= 0.40f * std::sin(2.f * angle - 4.4f * std::log(r + 0.06f));

    float thickness = 0.005f + 0.018f * std::exp(-r * 8.0f);
    float zOff = (randSigned() + randSigned()) * 0.5f * thickness;

    Vec3 radDir = g.basisU * std::cos(angle) + g.basisV * std::sin(angle);
    Vec3 tanDir = g.basisU * (-std::sin(angle)) + g.basisV * std::cos(angle);
    float vc = circularSpeed(g, r);

    p.pos = g.pos + radDir * r + g.normal * zOff;
    p.vel = g.vel + tanDir * (vc * (0.97f + 0.06f * rand01()))
                  + radDir * (vc * 0.035f * randSigned())
                  + g.normal * (vc * 0.025f * randSigned());
    p.kind = KindGreyStar;
    p.home = 1;
    p.lobe = 0;
    p.seed = rand01();
    p.age = initial ? rand01() * 12.f : 0.f;
    p.maxAge = 26.f + 22.f * rand01();
    p.minGoldDist = 9.f;

    float rare = std::pow(rand01(), 13.f);
    p.size = 0.00116f + 0.00125f * std::pow(rand01(), 3.f) + 0.0021f * rare;
    p.baseAlpha = 0.15f + 0.22f * std::pow(rand01(), 2.2f) + 0.30f * rare;
    p.sharpness = 9.5f;
    p.absorb = 0.f;

    Vec3 col = mix3({0.64f, 0.76f, 1.00f}, {0.96f, 0.95f, 0.95f}, u3);
    col = mix3(col, {1.00f, 0.88f, 0.72f}, 0.35f * (1.f - smoothstep(0.02f, 0.11f, r)));
    p.r = col.x; p.g = col.y; p.b = col.z;
}

void SimEngine::spawnGreyDust(SimParticle& p, bool initial) {
    const GalaxyBody& g = m_gal[1];
    float u1 = rand01(), u2 = rand01();
    float r = 0.028f + 0.255f * std::pow(u1, 0.82f);
    float angle = rand01() * kTau;

    bool darkLane = (rand01() < 0.36f && r > 0.065f && r < 0.245f);
    if (darkLane) {
        angle += 0.32f * std::sin(2.f * angle - 4.4f * std::log(r + 0.06f));
    } else {
        angle -= 0.36f * std::sin(2.f * angle - 4.4f * std::log(r + 0.06f));
    }

    float zOff = randSigned() * (darkLane ? 0.006f : 0.012f);
    Vec3 radDir = g.basisU * std::cos(angle) + g.basisV * std::sin(angle);
    Vec3 tanDir = g.basisU * (-std::sin(angle)) + g.basisV * std::cos(angle);
    float vc = circularSpeed(g, r);

    p.pos = g.pos + radDir * r + g.normal * zOff;
    p.vel = g.vel + tanDir * vc;
    p.kind = KindGreyDust;
    p.home = 1;
    p.lobe = 0;
    p.seed = rand01();
    p.age = initial ? rand01() * 12.f : 0.f;
    p.maxAge = 30.f + 20.f * rand01();
    p.minGoldDist = 9.f;
    p.sharpness = 3.2f;

    if (darkLane) {
        // Real 3D absorbing dark dust filament across the grey galaxy
        p.size = 0.011f + 0.011f * rand01();
        p.baseAlpha = 0.24f + 0.15f * rand01();
        p.absorb = 0.80f;
        p.r = 0.03f; p.g = 0.035f; p.b = 0.05f;
    } else {
        p.size = 0.012f + 0.014f * rand01();
        p.baseAlpha = (0.008f + 0.008f * rand01()) * (1.f - 0.35f * smoothstep(0.18f, 0.29f, r));
        p.absorb = 0.f;
        Vec3 col = mix3({0.80f, 0.86f, 0.96f}, {0.44f, 0.56f, 0.84f}, smoothstep(0.05f, 0.25f, r));
        p.r = col.x; p.g = col.y; p.b = col.z;
    }
}

void SimEngine::spawnRedEjecta(SimParticle& p, bool isCloud, bool initial) {
    const GalaxyBody& g = m_gal[1];
    float sgn = (rand01() < 0.5f) ? -1.f : 1.f;
    // Slight intrinsic nozzle tilt (-0.07 along basisU) around live wobbling normal
    Vec3 poleDir = normalize(g.normal * sgn - g.basisU * (0.07f * sgn));
    Vec3 b1 = normalize(cross(poleDir, g.basisU));
    if (lenSq(b1) < 1e-4f) b1 = normalize(cross(poleDir, g.basisV));
    Vec3 b2 = normalize(cross(poleDir, b1));

    float phi = rand01() * kTau;
    float coneAng = 0.04f + 0.29f * std::pow(rand01(), 0.78f);
    Vec3 launchDir = normalize(poleDir + (b1 * std::cos(phi) + b2 * std::sin(phi)) * std::sin(coneAng));

    // Velocity spectrum spans from capture-prone slower red stars (0.62) up to
    // brisk escaping fiery sparks (1.36) that curve visibly under Gold's gravity!
    float vSpeed = isCloud
        ? (0.62f + 0.58f * std::pow(rand01(), 1.1f))
        : (0.60f + 0.78f * std::pow(rand01(), 1.25f));

    p.pos = g.pos + launchDir * (0.018f + 0.015f * rand01());
    p.vel = g.vel + launchDir * vSpeed;
    p.kind = isCloud ? KindRedCloud : KindRedStar;
    p.home = 1;
    p.lobe = int8_t(sgn > 0.f ? 1 : -1);
    p.seed = rand01();
    p.maxAge = isCloud ? (2.2f + 2.0f * rand01()) : (3.4f + 3.4f * rand01());
    p.age = initial ? rand01() * p.maxAge : 0.f;
    p.minGoldDist = len(p.pos - m_gal[0].pos);

    if (isCloud) {
        p.size = 0.010f + 0.012f * rand01();
        p.baseAlpha = 0.052f + 0.048f * rand01();
        p.sharpness = 3.4f;
    } else {
        float rare = std::pow(rand01(), 11.f);
        p.size = 0.00120f + 0.00145f * std::pow(rand01(), 2.2f) + 0.0021f * rare;
        p.baseAlpha = 0.44f + 0.46f * std::pow(rand01(), 1.6f) + 0.35f * rare;
        p.sharpness = 9.0f;
    }
    p.absorb = 0.f;
    p.r = 1.0f; p.g = 0.45f; p.b = 0.20f;
}

void SimEngine::spawnGoldJet(SimParticle& p, bool initial) {
    const GalaxyBody& g = m_gal[0];
    float sgn = (rand01() < 0.5f) ? -1.f : 1.f;
    Vec3 poleDir = normalize(g.normal * sgn + g.basisU * (0.04f * sgn));
    Vec3 b1 = normalize(cross(poleDir, g.basisU));
    Vec3 b2 = normalize(cross(poleDir, b1));

    float phi = rand01() * kTau;
    float coneAng = 0.004f + 0.017f * std::pow(rand01(), 1.3f);
    Vec3 launchDir = normalize(poleDir + (b1 * std::cos(phi) + b2 * std::sin(phi)) * std::sin(coneAng));

    float vSpeed = 1.05f + 0.50f * rand01();
    p.pos = g.pos + launchDir * (0.012f + 0.018f * rand01());
    p.vel = g.vel + launchDir * vSpeed;
    p.kind = KindGoldJet;
    p.home = 0;
    p.lobe = int8_t(sgn > 0.f ? 1 : -1);
    p.seed = rand01();
    p.maxAge = 0.30f + 0.30f * rand01();
    p.age = initial ? rand01() * p.maxAge : 0.f;
    p.minGoldDist = 0.f;

    bool beamCloud = (rand01() < 0.68f);
    if (beamCloud) {
        p.size = 0.0030f + 0.0034f * rand01();
        p.baseAlpha = 0.085f + 0.075f * rand01();
        p.sharpness = 4.2f;
    } else {
        p.size = 0.0012f + 0.0014f * rand01();
        p.baseAlpha = 0.34f + 0.28f * rand01();
        p.sharpness = 9.0f;
    }
    p.absorb = 0.f;
    p.r = 1.0f; p.g = 0.84f; p.b = 0.44f;
}

void SimEngine::updateCoreGlows() {
    // Nested concentric volumetric glow layers centered on each galaxy's real 3D nucleus
    const int base = m_firstGlow;
    static const float goldSizes[6]  = {0.026f, 0.056f, 0.105f, 0.175f, 0.27f, 0.40f};
    static const float goldAlphas[6] = {0.72f,  0.38f,  0.18f,  0.085f, 0.042f, 0.020f};
    static const Vec3  goldCols[6]   = {
        {1.00f, 0.96f, 0.86f}, {1.00f, 0.86f, 0.56f}, {1.00f, 0.72f, 0.28f},
        {0.94f, 0.56f, 0.14f}, {0.72f, 0.38f, 0.08f}, {0.42f, 0.22f, 0.05f}
    };
    static const float greySizes[6]  = {0.020f, 0.044f, 0.082f, 0.140f, 0.22f, 0.31f};
    static const float greyAlphas[6] = {0.40f,  0.15f,  0.050f, 0.020f, 0.010f, 0.005f};
    static const Vec3  greyCols[6]   = {
        {0.98f, 0.97f, 1.00f}, {0.88f, 0.91f, 1.00f}, {0.72f, 0.79f, 0.94f},
        {0.54f, 0.62f, 0.82f}, {0.38f, 0.42f, 0.62f}, {0.26f, 0.18f, 0.28f}
    };

    for (int i = 0; i < 6; ++i) {
        SimParticle& pg = m_particles[base + i];
        pg.pos = m_gal[0].pos;
        pg.vel = m_gal[0].vel;
        pg.size = goldSizes[i];
        pg.baseAlpha = goldAlphas[i];
        pg.sharpness = (i == 0) ? 5.0f : 3.2f;
        pg.absorb = 0.f;
        pg.r = goldCols[i].x; pg.g = goldCols[i].y; pg.b = goldCols[i].z;

        SimParticle& pr = m_particles[base + 6 + i];
        pr.pos = m_gal[1].pos;
        pr.vel = m_gal[1].vel;
        pr.size = greySizes[i];
        pr.baseAlpha = greyAlphas[i];
        pr.sharpness = (i == 0) ? 5.2f : 3.2f;
        pr.absorb = 0.f;
        pr.r = greyCols[i].x; pr.g = greyCols[i].y; pr.b = greyCols[i].z;
    }
}

void SimEngine::stepBodies(float dt) {
    // 1. Symplectic Velocity-Verlet 2-body orbital integration
    const float m0 = m_gal[0].massBulge + m_gal[0].massDisc;
    const float m1 = m_gal[1].massBulge + m_gal[1].massDisc;
    const float mTot = m0 + m1;
    const float eps2 = 0.08f * 0.08f;

    auto coreAcc = [&](Vec3 rel) -> Vec3 {
        float d2 = lenSq(rel) + eps2;
        float inv = 1.f / (d2 * std::sqrt(d2));
        return rel * (-kG * mTot * inv);
    };

    Vec3 relPos = m_gal[1].pos - m_gal[0].pos;
    Vec3 relVel = m_gal[1].vel - m_gal[0].vel;

    Vec3 a0 = coreAcc(relPos);
    Vec3 vHalf = relVel + a0 * (0.5f * dt);
    relPos += vHalf * dt;
    Vec3 a1 = coreAcc(relPos);
    relVel = vHalf + a1 * (0.5f * dt);

    m_gal[0].pos = relPos * (-m1 / mTot);
    m_gal[0].vel = relVel * (-m1 / mTot);
    m_gal[1].pos = relPos * ( m0 / mTot);
    m_gal[1].vel = relVel * ( m0 / mTot);

    // 2. Real 3D Gravitational Tidal Quadrupole Torque + Euler Precession/Nutation
    float d2 = lenSq(relPos) + 0.14f * 0.14f;
    float invR5 = 1.f / (d2 * d2 * std::sqrt(d2));

    for (int i = 0; i < 2; ++i) {
        GalaxyBody& g = m_gal[i];
        float mOther = (i == 0) ? m1 : m0;
        Vec3 rVec = (i == 0) ? relPos : (relPos * -1.f);

        // Quadrupole tidal torque: tau = k * G * M_other / r^5 * (n . r) * (n x r)
        float nr = dot(g.normal, rVec);
        Vec3 tau = cross(g.normal, rVec) * (g.torqueGain * kG * mOther * nr * invR5);

        // Precess total angular momentum L under tidal torque
        g.angMomDir = normalize(g.angMomDir + tau * dt);

        // Euler rigid-body torque-free wobble of symmetry axis n around L,
        // plus direct nutation kick during close passages.
        Vec3 nNew = rotateAround(g.normal, g.angMomDir, g.wobbleOmega * dt);
        Vec3 nutation = cross(tau, nNew) * (0.45f * dt);
        nNew = normalize(nNew + nutation);

        // Keep nutation angle in a physically rich, lively band (18..48 deg)
        // so both galaxies visibly wobble and tilt without flipping chaotically.
        float cosTheta = clampf(dot(nNew, g.angMomDir), -1.f, 1.f);
        float minCos = (i == 0) ? 0.72f : 0.62f; // max tilt ~44 deg (Gold), ~52 deg (Grey)
        float maxCos = (i == 0) ? 0.91f : 0.84f; // min tilt ~24 deg (Gold), ~33 deg (Grey)
        if (cosTheta < minCos || cosTheta > maxCos) {
            float targetCos = clampf(cosTheta, minCos, maxCos);
            Vec3 perp = nNew - g.angMomDir * cosTheta;
            float pLen = len(perp);
            if (pLen > 1e-5f) {
                float sinTarget = std::sqrt(std::max(0.f, 1.f - targetCos * targetCos));
                nNew = normalize(g.angMomDir * targetCos + perp * (sinTarget / pLen));
            }
        }

        // Parallel-transport basisU smoothly with the wobbling normal
        Vec3 rotAxis = cross(g.normal, nNew);
        float rotSin = len(rotAxis);
        if (rotSin > 1e-6f) {
            float rotAng = std::asin(clampf(rotSin, 0.f, 1.f));
            g.basisU = rotateAround(g.basisU, rotAxis * (1.f / rotSin), rotAng);
        }
        g.normal = nNew;
        updateBases(g);

        g.patternAngle += g.patternOmega * dt;
        if (g.patternAngle > kTau) g.patternAngle -= kTau;
    }
}

Vec3 SimEngine::barycenter() const {
    const float m0 = m_gal[0].massBulge + m_gal[0].massDisc;
    const float m1 = m_gal[1].massBulge + m_gal[1].massDisc;
    return (m_gal[0].pos * m0 + m_gal[1].pos * m1) * (1.f / (m0 + m1));
}

CameraPose SimEngine::camera() const {
    const float a  = float(m_camAngle);
    const float ci = std::cos(kCamInclination), si = std::sin(kCamInclination);
    CameraPose cam;
    cam.target   = barycenter();
    cam.distance = kCamDistance;
    cam.zoom     = kCamZoom;
    if (m_focus >= 0 && m_focus < kGalaxies) {
        // Portrait view for previews: look at the galaxy from 40 degrees off its pole.
        const GalaxyBody& g = m_gal[m_focus];
        cam.target = g.pos;
        cam.zoom   = kCamZoom * m_focusZoom;
        cam.back   = normalize(g.normal * 0.766f + g.basisV * 0.643f);
        Vec3 up    = std::fabs(cam.back.y) < 0.95f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
        cam.right  = normalize(cross(up, cam.back));
        cam.down   = cross(cam.back, cam.right);
        return cam;
    }
    // Phase 0 sits on +z; the orbit plane is the x-z plane tipped about z.
    cam.back  = normalize(Vec3{std::sin(a) * ci, std::sin(a) * si, std::cos(a)});
    // Screen y is the world y axis, so the horizon stays level all the way round.
    cam.right = normalize(cross(Vec3{0.f, 1.f, 0.f}, cam.back));
    cam.down  = cross(cam.back, cam.right);
    return cam;
}

Vec3 SimEngine::gravityFrom(const GalaxyBody& g, const Vec3& p, float& outPot) const {
    Vec3 d = p - g.pos;
    float r2 = lenSq(d);

    // 1. Plummer bulge + dark halo
    float b2 = r2 + g.bulgeScale * g.bulgeScale;
    float invB = 1.f / std::sqrt(b2);
    float invB3 = invB / b2;
    Vec3 acc = d * (-kG * g.massBulge * invB3);
    outPot = -kG * g.massBulge * invB;

    // 2. Miyamoto-Nagai 3D oblate disc aligned with live wobbling symmetry axis n_hat
    float z = dot(d, g.normal);
    Vec3 dPerp = d - g.normal * z;
    float R2 = lenSq(dPerp);
    float s = std::sqrt(z * z + g.discC * g.discC);
    float B = g.discA + s;
    float D2 = R2 + B * B;
    float invD = 1.f / std::sqrt(D2);
    float invD3 = invD / D2;
    float factor = -kG * g.massDisc * invD3;

    acc += dPerp * factor + g.normal * (factor * (B / s) * z);
    outPot += -kG * g.massDisc * invD;

    // 3. Gentle rotating m=2 spiral density wave perturbation inside the disc
    if (R2 > 0.002f && R2 < g.discRadius * g.discRadius * 1.25f) {
        float x = dot(dPerp, g.basisU);
        float y = dot(dPerp, g.basisV);
        float R = std::sqrt(R2);
        float phi = std::atan2(y, x);
        float phase = 2.f * (phi - g.patternAngle) - 4.6f * std::log(R + 0.07f);
        float spiralAmp = 0.055f * kG * g.massDisc * invD3 * R * std::exp(-z * z * 220.f);
        float sVal = std::sin(phase);
        Vec3 radHat = dPerp * (1.f / R);
        Vec3 tanHat = cross(g.normal, radHat);
        acc += (radHat * (-2.3f * sVal) + tanHat * (1.0f * sVal)) * spiralAmp;
    }

    return acc;
}

Vec3 SimEngine::totalGravity(const Vec3& p, float& pot0, float& pot1) const {
    return gravityFrom(m_gal[0], p, pot0) + gravityFrom(m_gal[1], p, pot1);
}

void SimEngine::stepPhysicsSubstep(float dt) {
    stepBodies(dt);

    const GalaxyBody& gold = m_gal[0];
    const GalaxyBody& grey = m_gal[1];

    const int nDyn = m_firstSat;
    for (int i = 0; i < nDyn; ++i) {
        SimParticle& p = m_particles[i];
        p.age += dt;

        // Golden relativistic jet particles move nearly ballistically with light gravity
        if (p.kind == KindGoldJet) {
            if (p.age >= p.maxAge) {
                spawnGoldJet(p, false);
                continue;
            }
            float p0, p1;
            Vec3 acc = totalGravity(p.pos, p0, p1) * 0.25f;
            p.vel += acc * dt;
            p.pos += p.vel * dt;
            continue;
        }

        // Symplectic semi-implicit / leapfrog 3D gravitational update under BOTH galaxies
        float pot0 = 0.f, pot1 = 0.f;
        Vec3 acc = totalGravity(p.pos, pot0, pot1);

        // Mild physical radiative gas cooling / dynamical friction inside each disc:
        // keeps gas clouds crisp, helps stripped & captured stars circularize cleanly
        // into the receiving galaxy's wobbling plane rather than heating into a puffball.
        Vec3 d0 = p.pos - gold.pos;
        Vec3 d1 = p.pos - grey.pos;
        float r0 = len(d0);
        float r1 = len(d1);
        if (r0 < p.minGoldDist) p.minGoldDist = r0;

        bool isDust = (p.kind == KindGoldDust || p.kind == KindGreyDust);
        bool isRed  = (p.kind == KindRedStar  || p.kind == KindRedCloud);

        // Apply subtle dynamical cooling when well inside a galaxy's disc potential
        auto applyDiscCooling = [&](const GalaxyBody& g, Vec3 d, float r, float strength) {
            if (r < 0.025f || r > g.discRadius * 1.15f) return;
            float z = dot(d, g.normal);
            Vec3 dPerp = d - g.normal * z;
            float R = len(dPerp);
            if (R < 0.02f) return;
            Vec3 radHat = dPerp * (1.f / R);
            Vec3 tanHat = cross(g.normal, radHat);
            float vc = circularSpeed(g, R);
            Vec3 targetVel = g.vel + tanHat * vc;
            Vec3 dv = targetVel - p.vel;
            float w = smoothstep(g.discRadius * 1.15f, g.discRadius * 0.35f, r) * strength;
            // Stronger vertical damping than radial so discs stay elegantly thin
            float dvZ = dot(dv, g.normal);
            acc += dv * w + g.normal * (dvZ * w * 1.6f);
        };

        if (isDust) {
            if (r0 < gold.discRadius * 1.1f) applyDiscCooling(gold, d0, r0, 0.42f);
            if (r1 < grey.discRadius * 1.1f) applyDiscCooling(grey, d1, r1, 0.45f);
        } else if (isRed) {
            // Red ejecta experiences ZERO artificial damping near Grey — pure ballistic
            // 3D gravity! Only when genuinely captured deep into Gold's potential well
            // does gentle dynamical friction settle captured red stars into Gold's disc.
            if (r0 < 0.36f) {
                Vec3 relV0 = p.vel - gold.vel;
                float energy0 = 0.5f * lenSq(relV0) + pot0;
                if (energy0 < 0.08f) {
                    applyDiscCooling(gold, d0, r0, 0.72f);
                }
            }
        } else {
            // Very gentle cooling on disc stars (leaves outer tidal stripping 100% free!)
            if (r0 < gold.discRadius * 0.95f) applyDiscCooling(gold, d0, r0, 0.075f);
            if (r1 < grey.discRadius * 0.95f) applyDiscCooling(grey, d1, r1, 0.085f);
        }

        p.vel += acc * dt;
        p.pos += p.vel * dt;

        // Recycle particles that escaped far outside the encounter or completed their
        // cooling lifetime (while allowing captured red stars to live longer in orbit!)
        float rCom2 = lenSq(p.pos);
        if (isRed) {
            bool capturedByGold = (p.minGoldDist < 0.38f && r0 < 0.52f);
            float effectiveMaxAge = capturedByGold ? (p.maxAge * 2.2f) : p.maxAge;
            if (p.age >= effectiveMaxAge || rCom2 > 2.6f * 2.6f) {
                spawnRedEjecta(p, p.kind == KindRedCloud, false);
            }
        } else {
            bool escaped = (rCom2 > 2.1f * 2.1f);
            bool expired = (p.age >= p.maxAge);
            if (escaped || expired) {
                if (p.kind == KindGoldStar) spawnGoldStar(p, false);
                else if (p.kind == KindGoldDust) spawnGoldDust(p, false);
                else if (p.kind == KindGreyStar) spawnGreyStar(p, false);
                else if (p.kind == KindGreyDust) spawnGreyDust(p, false);
            }
        }
    }

    stepSatellites(dt);

    updateCoreGlows();
    updateSatelliteGlows();
    m_simTime += double(dt);
    ++m_serial;
}

void SimEngine::step(float realDt, float speed, float cameraOrbitMinutes) {
    realDt = clampf(realDt, 0.f, 0.25f);
    if (realDt <= 0.f) return;
    m_realTime += double(realDt);

    speed = clampf(speed, 0.f, 4.f);
    const float animDt = realDt * speed;
    if (animDt <= 0.f) return;
    m_animTime += double(animDt);

    // The camera circles the barycentre once per cameraOrbitMinutes at speed 1
    // (0 holds it still).
    ++m_serial;
    if (cameraOrbitMinutes > 0.f) {
        m_camAngle = std::fmod(m_camAngle + double(animDt) * double(kTau) / (60.0 * double(cameraOrbitMinutes)),
                               double(kTau));
    }

    // Speed 1 -> 0.095 sim-seconds per real second.
    float simDt = animDt * 0.095f;

    // Substep cleanly so Velocity-Verlet stays rock-solid even at low FPS / high speed
    const float maxSub = 0.016f;
    int substeps = std::max(1, int(std::ceil(simDt / maxSub)));
    substeps = std::min(substeps, 16);
    float dt = simDt / float(substeps);
    for (int s = 0; s < substeps; ++s) {
        stepPhysicsSubstep(dt);
    }
}

void SimEngine::advanceToTime(double targetRealSeconds, float speed, float cameraOrbitMinutes) {
    if (targetRealSeconds < m_realTime - 1e-4) {
        reset(42u);
    }
    double remaining = targetRealSeconds - m_realTime;
    const double chunk = 1.0 / 30.0;
    while (remaining > 1e-5) {
        double d = std::min(remaining, chunk);
        step(float(d), speed, 0.f);
        remaining -= d;
    }
    // Fixed-time renders place the camera in closed form so the same time always
    // gives the same view, whatever order the properties were set in.
    m_camAngle = cameraOrbitMinutes > 0.f
        ? std::fmod(m_animTime * double(kTau) / (60.0 * double(cameraOrbitMinutes)), double(kTau))
        : 0.0;
    ++m_serial;
}
