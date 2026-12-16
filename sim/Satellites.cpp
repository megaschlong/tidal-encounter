// SPDX-License-Identifier: MIT
//
// The sixteen satellite galaxies.
//
// They are light test bodies: each one, and every star in it, feels the combined
// mass of the central pair (a softened point mass at the barycentre) plus the
// satellite's own bulge and disc. They do not pull on each other or on the pair.
// That keeps their orbits regular, long-lived ellipses (slowly precessing
// rosettes, since the central mass is extended) while the tide of the central
// mass still stretches and strips them on every plunge through the middle.
//
// Their potentials are deliberately shallow-cored, so they rotate almost like
// solid bodies. Bars, arms, rings and clumps are then made of real orbiting stars
// and survive for many rotations; stars are reborn on the pattern as they age.
//
// One satellite, the ringed companion, rides another: it orbits Fornax A, and it
// and its stars feel Fornax A's gravity as well as the central mass.
#include "SimEngine.h"
#include "VecMath.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
constexpr float kCentralMass = 3.0f;  // golden primary (2.0) + white companion (1.0)
constexpr float kCentralSoft = 0.40f; // roughly the size of the pair's own orbit

enum PopKind : uint8_t { PopDisc, PopArm, PopBar, PopSpheroid, PopRing, PopPolarRing, PopClump, PopPlume, PopShell };
enum PopLook : uint8_t { LookStar, LookKnot, LookGas, LookDust };

// One stellar or gas population of a satellite: where its members are born, how
// they move, and how they are drawn.
struct PopSpec {
    PopKind kind = PopDisc;
    PopLook look = LookStar;
    int   count = 0;
    float rMin = 0.f, rMax = 0.f; // radial range (ring: radius and width; bar: half-width and half-length)
    float scale = 0.f;            // disc: exponential scale length (0 = uniform); arm: width;
                                  // spheroid: orbit-plane scatter; clump: size; plume: launch speed
    float thick = 0.004f;         // thickness out of the plane
    int   n = 1;                  // number of arms or clumps; shell debris: which swallowed dwarf
    float phase = 0.f;            // arm/bar angle offset from the pattern
    Vec3  colA{1, 1, 1}, colB{1, 1, 1}; // inner -> outer colour
    float alpha = 1.f;            // brightness scale
    float size = 1.f;             // sprite size scale
    float lifeMin = 10.f, lifeMax = 16.f; // sim-seconds before the member is reborn
    float fadeIn = 0.08f, fadeOut = 0.85f;
    // Shell debris only: a dwarf galaxy is let go at rest-ish at releaseR from the
    // nucleus, falls in and is torn apart; a new one arrives every 'epoch' sim-seconds.
    float epoch = 0.f;
    float releaseR = 0.f, releaseSize = 0.f; // where, and its half-length along the line of fall
    float sigma = 0.f;            // its stars' random speeds, as a fraction of the circular speed there
    float spin = 0.f;             // its sideways speed, likewise (0 = straight in: shells; more: loops)
    float cone = 0.f;             // its width across the line of fall, in radians as seen from the nucleus
};

struct GlowSpec {
    float along; // offset along the bar (0 = nucleus)
    float size;
    float alpha;
    Vec3  col;
};

struct OrbitSpec {
    float apo, peri;     // farthest and nearest distance from the barycentre
    float incl, node;    // tilt of the orbit plane out of the x-z plane, and where it crosses it
    float argApo;        // direction of the apocentre within the orbit plane
    float phase;         // fraction of a radial period already elapsed at start
};

struct SatSpec {
    const char* name;
    float radius;      // disc / body radius
    float mass;
    float bulgeFrac;   // share of the mass in the spheroidal component
    float bulgeScale;  // Plummer scale, as a fraction of radius
    float discA;       // Miyamoto-Nagai radial scale, as a fraction of radius
    float discC;       // ... and vertical scale
    float pitchK;      // arm winding: angle = -pitchK * ln(r / r0)
    float r0;          // radius where the arms start (the bar ends)
    float patternR;    // the pattern turns with the stars at this radius
    Vec3  spin;        // initial spin axis
    float torque;      // how strongly the central tide tips the spin axis
    std::vector<GlowSpec> glows;
    std::vector<PopSpec> pops;
    int   parent = -1;  // satellite index this one orbits (-1 = only the central mass)
};

// ---- population builders -------------------------------------------------------

PopSpec disc(int count, float rMin, float rMax, float scaleLength, float thick, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopDisc; p.count = count; p.rMin = rMin; p.rMax = rMax; p.scale = scaleLength;
    p.thick = thick; p.colA = a; p.colB = b; p.alpha = alpha; p.lifeMin = 4.5f; p.lifeMax = 8.f;
    return p;
}
PopSpec arms(int count, int nArms, float rMin, float rMax, float width, float phase, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopArm; p.count = count; p.n = nArms; p.rMin = rMin; p.rMax = rMax; p.scale = width;
    p.phase = phase; p.colA = a; p.colB = b; p.alpha = alpha;
    p.lifeMin = 0.9f; p.lifeMax = 7.f; p.fadeIn = 0.12f; p.fadeOut = 0.62f;
    return p;
}
PopSpec bar(int count, float halfLength, float halfWidth, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopBar; p.count = count; p.rMin = halfWidth; p.rMax = halfLength;
    p.colA = a; p.colB = b; p.alpha = alpha;
    p.lifeMin = 0.9f; p.lifeMax = 7.f; p.fadeIn = 0.14f; p.fadeOut = 0.60f;
    return p;
}
PopSpec spheroid(int count, float scaleRadius, float rMax, float scatter, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopSpheroid; p.count = count; p.rMin = scaleRadius; p.rMax = rMax; p.scale = scatter;
    p.colA = a; p.colB = b; p.alpha = alpha; p.lifeMin = 4.5f; p.lifeMax = 8.f;
    return p;
}
PopSpec ring(int count, float radius, float width, float thick, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopRing; p.count = count; p.rMin = radius; p.rMax = width; p.thick = thick;
    p.colA = a; p.colB = b; p.alpha = alpha; p.lifeMin = 4.f; p.lifeMax = 7.f;
    return p;
}
PopSpec polarRing(int count, float radius, float width, float thick, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p = ring(count, radius, width, thick, a, b, alpha);
    p.kind = PopPolarRing;
    return p;
}
PopSpec clumps(int count, int nClumps, float rMin, float rMax, float sigma, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopClump; p.count = count; p.n = nClumps; p.rMin = rMin; p.rMax = rMax; p.scale = sigma;
    p.colA = a; p.colB = b; p.alpha = alpha;
    p.lifeMin = 2.5f; p.lifeMax = 5.f; p.fadeIn = 0.15f; p.fadeOut = 0.6f;
    return p;
}
PopSpec plume(int count, float speed, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopPlume; p.look = LookGas; p.count = count; p.scale = speed;
    p.colA = a; p.colB = b; p.alpha = alpha; p.size = 0.6f;
    p.lifeMin = 0.9f; p.lifeMax = 1.7f; p.fadeIn = 0.1f; p.fadeOut = 0.35f;
    return p;
}
// Debris of swallowed dwarf galaxies (see spawnSat). 'stream' picks the dwarf, so
// populations with the same stream are the stars and the gas of one dwarf.
PopSpec shells(int count, int stream, float releaseR, float releaseSize, float cone, float sigma, float spin,
               float epoch, Vec3 a, Vec3 b, float alpha = 1.f) {
    PopSpec p; p.kind = PopShell; p.cone = cone; p.count = count; p.n = stream; p.releaseR = releaseR; p.releaseSize = releaseSize;
    p.sigma = sigma; p.spin = spin; p.epoch = epoch; p.colA = a; p.colB = b; p.alpha = alpha;
    return p;
}
PopSpec as(PopSpec p, PopLook look, float size = 1.f) { p.look = look; p.size = size; return p; }

const Vec3 kDarkDust{0.085f, 0.050f, 0.035f};

// Four nested glow layers around the nucleus, hot core -> faint halo.
std::vector<GlowSpec> coreGlow(float radius, float strength, Vec3 core, Vec3 mid, Vec3 halo) {
    return {
        {0.f, radius * 0.11f, 0.50f * strength, core},
        {0.f, radius * 0.27f, 0.21f * strength, mid},
        {0.f, radius * 0.55f, 0.075f * strength, mix3(mid, halo, 0.6f)},
        {0.f, radius * 1.00f, 0.024f * strength, halo},
    };
}
// Glow blobs strung along a bar, both sides of the nucleus.
void addBarGlow(std::vector<GlowSpec>& g, float halfLength, float size, float alpha, Vec3 col) {
    for (float f : {0.38f, 0.72f}) {
        g.push_back({ halfLength * f, size, alpha * (1.15f - f * 0.6f), col});
        g.push_back({-halfLength * f, size, alpha * (1.15f - f * 0.6f), col});
    }
}

std::vector<SatSpec> buildSpecs() {
    std::vector<SatSpec> v;
    const float kHalfPi = 0.5f * kPi;

    // 1. The Milky Way: a barred spiral. Yellow-white bulge and bar of old stars,
    // two major and two minor arms of young blue stars starting at the bar ends,
    // pink star-forming regions strung along them and dust lanes on their inner edges.
    {
        SatSpec s{"Milky Way", 0.20f, 0.18f, 0.33f, 0.50f, 0.85f, 0.06f, 2.8f, 0.062f, 0.09f, {0.30f, 0.52f, 0.80f}, 2.0f, {}, {}};
        s.glows = coreGlow(0.19f, 1.25f, {1.f, 0.95f, 0.80f}, {1.f, 0.86f, 0.58f}, {0.58f, 0.64f, 0.90f});
        addBarGlow(s.glows, 0.062f, 0.021f, 0.115f, {1.f, 0.84f, 0.55f});
        s.pops = {
            spheroid(420, 0.012f, 0.045f, 1.5f, {1.f, 0.90f, 0.66f}, {1.f, 0.84f, 0.55f}),
            bar(560, 0.062f, 0.017f, {1.f, 0.87f, 0.60f}, {1.f, 0.80f, 0.50f}, 1.1f),
            disc(900, 0.03f, 0.20f, 0.060f, 0.006f, {1.f, 0.92f, 0.76f}, {0.80f, 0.84f, 0.95f}, 0.62f),
            as(disc(260, 0.03f, 0.19f, 0.060f, 0.005f, {0.95f, 0.80f, 0.55f}, {0.50f, 0.58f, 0.90f}, 1.5f), LookGas),
            arms(1250, 2, 0.060f, 0.20f, 0.017f, 0.f, {0.82f, 0.90f, 1.f}, {0.52f, 0.68f, 1.f}, 1.45f),
            arms(620, 2, 0.075f, 0.19f, 0.014f, kHalfPi, {0.80f, 0.88f, 1.f}, {0.56f, 0.70f, 1.f}, 1.1f),
            as(arms(64, 2, 0.07f, 0.19f, 0.008f, 0.f, {1.f, 0.40f, 0.58f}, {1.f, 0.34f, 0.50f}), LookKnot),
            as(arms(34, 2, 0.08f, 0.18f, 0.008f, kHalfPi, {1.f, 0.42f, 0.60f}, {1.f, 0.34f, 0.50f}), LookKnot, 0.9f),
            as(arms(230, 2, 0.065f, 0.18f, 0.007f, -0.22f, kDarkDust, kDarkDust), LookDust),
            as(arms(110, 2, 0.08f, 0.17f, 0.007f, kHalfPi - 0.22f, kDarkDust, kDarkDust, 0.8f), LookDust),
            as(arms(480, 2, 0.06f, 0.20f, 0.018f, 0.f, {0.50f, 0.66f, 1.f}, {0.36f, 0.52f, 0.98f}, 2.4f), LookGas, 0.7f),
            as(arms(240, 2, 0.075f, 0.19f, 0.015f, kHalfPi, {0.50f, 0.66f, 1.f}, {0.36f, 0.52f, 0.98f}, 1.8f), LookGas, 0.7f),
        };
        v.push_back(s);
    }
    // 2. Whirlpool: a grand-design spiral, two bold blue arms with pink knots.
    {
        SatSpec s{"Whirlpool", 0.14f, 0.11f, 0.30f, 0.50f, 0.85f, 0.05f, 3.2f, 0.030f, 0.06f, {-0.62f, 0.38f, 0.68f}, 2.2f, {}, {}};
        s.glows = coreGlow(0.11f, 0.95f, {1.f, 0.94f, 0.78f}, {1.f, 0.84f, 0.55f}, {0.42f, 0.58f, 1.f});
        s.pops = {
            spheroid(220, 0.008f, 0.030f, 1.5f, {1.f, 0.88f, 0.60f}, {1.f, 0.82f, 0.50f}),
            disc(450, 0.015f, 0.14f, 0.040f, 0.005f, {1.f, 0.90f, 0.75f}, {0.70f, 0.80f, 1.f}, 0.55f),
            arms(1000, 2, 0.030f, 0.14f, 0.008f, 0.f, {0.66f, 0.80f, 1.f}, {0.40f, 0.60f, 1.f}, 1.45f),
            as(arms(70, 2, 0.035f, 0.135f, 0.006f, 0.f, {1.f, 0.38f, 0.62f}, {1.f, 0.32f, 0.55f}), LookKnot),
            as(arms(170, 2, 0.030f, 0.13f, 0.006f, -0.20f, kDarkDust, kDarkDust), LookDust),
            as(arms(360, 2, 0.030f, 0.14f, 0.009f, 0.f, {0.40f, 0.60f, 1.f}, {0.30f, 0.48f, 1.f}, 2.5f), LookGas, 0.5f),
        };
        v.push_back(s);
    }
    // 3. Sombrero: a huge luminous bulge wearing a thin disc with a dark dust ring.
    {
        SatSpec s{"Sombrero", 0.13f, 0.11f, 0.70f, 0.45f, 0.85f, 0.03f, 4.f, 0.03f, 0.07f, {0.16f, 0.96f, -0.22f}, 1.6f, {}, {}};
        s.glows = {
            {0.f, 0.018f, 0.62f, {1.f, 0.97f, 0.88f}}, {0.f, 0.042f, 0.34f, {1.f, 0.93f, 0.78f}},
            {0.f, 0.078f, 0.17f, {1.f, 0.88f, 0.68f}}, {0.f, 0.125f, 0.065f, {0.95f, 0.80f, 0.60f}},
        };
        s.pops = {
            spheroid(820, 0.020f, 0.085f, 0.9f, {1.f, 0.95f, 0.82f}, {1.f, 0.90f, 0.72f}),
            disc(520, 0.03f, 0.125f, 0.f, 0.003f, {1.f, 0.90f, 0.70f}, {0.95f, 0.85f, 0.70f}, 0.95f),
            as(disc(260, 0.03f, 0.120f, 0.f, 0.003f, {1.f, 0.84f, 0.58f}, {0.95f, 0.76f, 0.52f}, 1.6f), LookGas, 0.38f),
            ring(170, 0.113f, 0.010f, 0.003f, {0.90f, 0.88f, 0.90f}, {0.80f, 0.85f, 1.f}, 0.7f),
            as(ring(280, 0.100f, 0.009f, 0.002f, {0.07f, 0.045f, 0.03f}, {0.07f, 0.045f, 0.03f}, 1.3f), LookDust),
        };
        v.push_back(s);
    }
    // 4. Giant elliptical: a smooth golden swarm of stars on randomly oriented orbits.
    {
        SatSpec s{"Giant elliptical", 0.12f, 0.09f, 1.0f, 0.42f, 0.85f, 0.2f, 4.f, 0.03f, 0.06f, {0.5f, 0.3f, 0.8f}, 0.f, {}, {}};
        s.glows = {
            {0.f, 0.022f, 0.60f, {1.f, 0.93f, 0.75f}}, {0.f, 0.050f, 0.30f, {1.f, 0.84f, 0.56f}},
            {0.f, 0.095f, 0.13f, {0.95f, 0.72f, 0.42f}}, {0.f, 0.160f, 0.045f, {0.80f, 0.55f, 0.30f}},
        };
        s.pops = { spheroid(1300, 0.028f, 0.12f, 6.f, {1.f, 0.88f, 0.60f}, {1.f, 0.78f, 0.46f}, 0.95f) };
        v.push_back(s);
    }
    // 5. Ring galaxy: a yellow nucleus inside a detached ring of blue stars.
    {
        SatSpec s{"Ring galaxy", 0.12f, 0.10f, 0.50f, 0.50f, 0.85f, 0.05f, 4.f, 0.03f, 0.095f, {0.70f, -0.30f, 0.65f}, 2.0f, {}, {}};
        s.glows = coreGlow(0.06f, 1.0f, {1.f, 0.95f, 0.75f}, {1.f, 0.84f, 0.50f}, {0.9f, 0.7f, 0.4f});
        s.pops = {
            spheroid(300, 0.010f, 0.035f, 2.f, {1.f, 0.86f, 0.52f}, {1.f, 0.80f, 0.45f}),
            ring(900, 0.095f, 0.011f, 0.004f, {0.60f, 0.78f, 1.f}, {0.42f, 0.62f, 1.f}, 1.3f),
            as(ring(60, 0.095f, 0.009f, 0.003f, {0.80f, 0.95f, 1.f}, {0.70f, 0.90f, 1.f}), LookKnot),
            as(ring(260, 0.095f, 0.012f, 0.004f, {0.32f, 0.52f, 1.f}, {0.30f, 0.50f, 1.f}, 2.2f), LookGas, 0.5f),
        };
        v.push_back(s);
    }
    // 6. Starburst: a small disc studded with magenta star-forming clumps, blowing
    // red gas out along its poles.
    {
        SatSpec s{"Starburst", 0.085f, 0.04f, 0.40f, 0.55f, 0.85f, 0.07f, 4.f, 0.03f, 0.04f, {0.55f, 0.20f, -0.80f}, 2.4f, {}, {}};
        s.glows = coreGlow(0.07f, 1.0f, {1.f, 0.92f, 0.85f}, {1.f, 0.62f, 0.62f}, {0.9f, 0.3f, 0.4f});
        s.pops = {
            disc(560, 0.008f, 0.085f, 0.028f, 0.005f, {1.f, 0.82f, 0.62f}, {1.f, 0.72f, 0.50f}, 1.15f),
            clumps(330, 5, 0.012f, 0.050f, 0.007f, {1.f, 0.50f, 0.75f}, {0.95f, 0.40f, 0.80f}),
            as(clumps(70, 5, 0.012f, 0.050f, 0.005f, {1.f, 0.35f, 0.60f}, {1.f, 0.35f, 0.60f}), LookKnot),
            plume(150, 0.34f, {1.f, 0.22f, 0.16f}, {0.90f, 0.12f, 0.20f}, 1.5f),
            as(disc(90, 0.010f, 0.060f, 0.f, 0.003f, {0.09f, 0.03f, 0.02f}, {0.09f, 0.03f, 0.02f}), LookDust),
        };
        v.push_back(s);
    }
    // 7. Magellanic irregular: an off-kilter bar, one ragged arm and bright cyan clumps.
    {
        SatSpec s{"Magellanic irregular", 0.09f, 0.05f, 0.35f, 0.70f, 0.90f, 0.08f, 2.6f, 0.035f, 0.045f, {-0.35f, 0.70f, 0.62f}, 2.4f, {}, {}};
        s.glows = coreGlow(0.06f, 0.7f, {0.90f, 0.96f, 1.f}, {0.60f, 0.85f, 1.f}, {0.3f, 0.6f, 0.9f});
        addBarGlow(s.glows, 0.035f, 0.014f, 0.09f, {0.75f, 0.90f, 1.f});
        s.pops = {
            bar(320, 0.035f, 0.011f, {0.85f, 0.92f, 1.f}, {0.75f, 0.88f, 1.f}, 1.2f),
            arms(320, 1, 0.035f, 0.09f, 0.009f, 0.f, {0.55f, 0.85f, 1.f}, {0.45f, 0.78f, 1.f}, 1.3f),
            disc(260, 0.010f, 0.09f, 0.035f, 0.006f, {0.80f, 0.88f, 1.f}, {0.60f, 0.75f, 0.95f}, 0.5f),
            clumps(200, 4, 0.030f, 0.075f, 0.006f, {0.60f, 0.95f, 1.f}, {0.80f, 1.f, 1.f}),
            as(clumps(50, 4, 0.030f, 0.075f, 0.004f, {1.f, 0.40f, 0.60f}, {1.f, 0.40f, 0.60f}), LookKnot),
        };
        v.push_back(s);
    }
    // 8. Red spiral: an old, dusty, tightly wound spiral whose star formation has faded.
    {
        SatSpec s{"Red spiral", 0.115f, 0.10f, 0.40f, 0.50f, 0.85f, 0.05f, 3.4f, 0.025f, 0.05f, {0.20f, -0.45f, 0.87f}, 2.0f, {}, {}};
        s.glows = coreGlow(0.10f, 1.0f, {1.f, 0.88f, 0.62f}, {1.f, 0.66f, 0.36f}, {0.8f, 0.3f, 0.18f});
        s.pops = {
            spheroid(260, 0.010f, 0.035f, 1.5f, {1.f, 0.78f, 0.48f}, {1.f, 0.70f, 0.40f}),
            disc(600, 0.015f, 0.115f, 0.040f, 0.005f, {1.f, 0.62f, 0.36f}, {0.92f, 0.42f, 0.26f}, 0.8f),
            arms(560, 2, 0.030f, 0.11f, 0.008f, 0.f, {1.f, 0.66f, 0.38f}, {1.f, 0.50f, 0.30f}, 1.35f),
            as(arms(180, 2, 0.030f, 0.11f, 0.009f, 0.f, {1.f, 0.45f, 0.22f}, {0.9f, 0.30f, 0.16f}, 2.2f), LookGas, 0.5f),
            as(disc(190, 0.020f, 0.10f, 0.f, 0.003f, {0.07f, 0.03f, 0.02f}, {0.07f, 0.03f, 0.02f}), LookDust),
            as(disc(110, 0.020f, 0.11f, 0.f, 0.004f, {0.90f, 0.30f, 0.15f}, {0.70f, 0.20f, 0.12f}), LookGas, 0.8f),
        };
        v.push_back(s);
    }
    // 9. Green pea: a tiny, intensely star-forming dwarf glowing emission-line green.
    {
        SatSpec s{"Green pea", 0.045f, 0.007f, 0.80f, 0.50f, 0.85f, 0.2f, 4.f, 0.01f, 0.02f, {0.4f, 0.6f, -0.7f}, 1.5f, {}, {}};
        s.glows = {
            {0.f, 0.011f, 0.52f, {0.78f, 1.f, 0.86f}}, {0.f, 0.027f, 0.24f, {0.40f, 1.f, 0.65f}},
            {0.f, 0.058f, 0.075f, {0.20f, 0.80f, 0.50f}},
        };
        s.pops = {
            spheroid(270, 0.008f, 0.040f, 3.f, {0.50f, 1.f, 0.68f}, {0.62f, 1.f, 0.86f}),
            clumps(130, 3, 0.008f, 0.026f, 0.005f, {0.36f, 1.f, 0.70f}, {0.70f, 1.f, 0.90f}, 1.1f),
        };
        v.push_back(s);
    }
    // 10. Lavender flocculent: many short, tightly wound violet arms.
    {
        SatSpec s{"Lavender spiral", 0.12f, 0.10f, 0.30f, 0.50f, 0.85f, 0.05f, 2.6f, 0.025f, 0.055f, {-0.75f, -0.25f, 0.61f}, 2.0f, {}, {}};
        s.glows = coreGlow(0.10f, 0.9f, {1.f, 0.92f, 0.85f}, {0.95f, 0.75f, 0.85f}, {0.5f, 0.38f, 0.95f});
        s.pops = {
            spheroid(200, 0.008f, 0.030f, 1.5f, {1.f, 0.85f, 0.70f}, {1.f, 0.80f, 0.70f}),
            disc(450, 0.015f, 0.12f, 0.040f, 0.005f, {0.92f, 0.85f, 1.f}, {0.70f, 0.66f, 1.f}, 0.55f),
            arms(950, 5, 0.030f, 0.12f, 0.005f, 0.f, {0.84f, 0.70f, 1.f}, {0.62f, 0.55f, 1.f}, 1.4f),
            as(arms(50, 5, 0.035f, 0.115f, 0.005f, 0.f, {1.f, 0.45f, 0.85f}, {1.f, 0.45f, 0.85f}), LookKnot),
            as(arms(330, 5, 0.030f, 0.12f, 0.006f, 0.f, {0.58f, 0.38f, 1.f}, {0.45f, 0.30f, 0.90f}, 2.4f), LookGas, 0.45f),
        };
        v.push_back(s);
    }
    // 11. Needle: a razor-thin disc that lies almost in the camera's orbital plane, so
    // it is always seen close to edge-on, split by its dust lane.
    {
        SatSpec s{"Needle", 0.16f, 0.12f, 0.25f, 0.50f, 0.85f, 0.03f, 4.f, 0.03f, 0.07f, {0.08f, 1.f, 0.05f}, 0.8f, {}, {}};
        s.glows = coreGlow(0.07f, 0.9f, {1.f, 0.94f, 0.78f}, {1.f, 0.84f, 0.56f}, {0.9f, 0.75f, 0.5f});
        s.pops = {
            disc(1000, 0.010f, 0.16f, 0.050f, 0.0028f, {1.f, 0.90f, 0.72f}, {0.72f, 0.82f, 1.f}, 1.1f),
            as(disc(200, 0.010f, 0.15f, 0.050f, 0.0025f, {1.f, 0.82f, 0.55f}, {0.6f, 0.7f, 1.f}, 1.8f), LookGas, 0.5f),
            spheroid(180, 0.008f, 0.030f, 1.2f, {1.f, 0.88f, 0.62f}, {1.f, 0.82f, 0.55f}),
            as(disc(330, 0.020f, 0.15f, 0.f, 0.0012f, {0.07f, 0.045f, 0.03f}, {0.07f, 0.045f, 0.03f}, 1.2f), LookDust),
        };
        v.push_back(s);
    }
    // 12. Polar ring: a small golden lens circled over its poles by a ring of blue stars.
    {
        SatSpec s{"Polar ring", 0.11f, 0.06f, 0.60f, 0.50f, 0.85f, 0.10f, 4.f, 0.03f, 0.03f, {0.85f, 0.45f, 0.28f}, 1.2f, {}, {}};
        s.glows = coreGlow(0.065f, 1.0f, {1.f, 0.94f, 0.76f}, {1.f, 0.82f, 0.50f}, {0.9f, 0.7f, 0.4f});
        s.pops = {
            spheroid(240, 0.010f, 0.040f, 0.8f, {1.f, 0.84f, 0.52f}, {1.f, 0.78f, 0.45f}),
            disc(200, 0.008f, 0.050f, 0.020f, 0.003f, {1.f, 0.86f, 0.60f}, {1.f, 0.80f, 0.55f}, 0.8f),
            polarRing(700, 0.092f, 0.010f, 0.006f, {0.62f, 0.80f, 1.f}, {0.50f, 0.70f, 1.f}),
            as(polarRing(120, 0.092f, 0.013f, 0.006f, {0.35f, 0.55f, 1.f}, {0.35f, 0.55f, 1.f}), LookGas, 0.8f),
            as(polarRing(40, 0.092f, 0.008f, 0.004f, {1.f, 0.50f, 0.70f}, {1.f, 0.50f, 0.70f}), LookKnot),
        };
        v.push_back(s);
    }
    // 13. Dwarf elliptical: a faint rose-coloured ball of old stars.
    {
        SatSpec s{"Rose dwarf", 0.05f, 0.008f, 1.0f, 0.50f, 0.85f, 0.2f, 4.f, 0.01f, 0.02f, {-0.3f, 0.8f, 0.5f}, 0.f, {}, {}};
        s.glows = {
            {0.f, 0.012f, 0.42f, {1.f, 0.86f, 0.82f}}, {0.f, 0.030f, 0.20f, {1.f, 0.68f, 0.66f}},
            {0.f, 0.062f, 0.07f, {0.9f, 0.45f, 0.5f}},
        };
        s.pops = { spheroid(380, 0.012f, 0.050f, 4.f, {1.f, 0.74f, 0.70f}, {1.f, 0.62f, 0.66f}) };
        v.push_back(s);
    }
    // 14. Barred ring spiral: a strong golden bar inside a turquoise ring, with two
    // open turquoise arms sweeping off the bar's ends.
    {
        SatSpec s{"Turquoise barred spiral", 0.14f, 0.12f, 0.35f, 0.55f, 0.85f, 0.05f, 2.6f, 0.058f, 0.07f, {-0.20f, 0.42f, -0.88f}, 2.0f, {}, {}};
        s.glows = coreGlow(0.10f, 0.95f, {1.f, 0.94f, 0.76f}, {1.f, 0.82f, 0.48f}, {0.3f, 0.8f, 0.85f});
        addBarGlow(s.glows, 0.058f, 0.018f, 0.11f, {1.f, 0.80f, 0.46f});
        s.pops = {
            spheroid(220, 0.009f, 0.032f, 1.5f, {1.f, 0.86f, 0.55f}, {1.f, 0.80f, 0.48f}),
            bar(420, 0.058f, 0.013f, {1.f, 0.82f, 0.48f}, {1.f, 0.76f, 0.42f}),
            ring(260, 0.060f, 0.006f, 0.003f, {0.50f, 0.95f, 0.95f}, {0.40f, 0.90f, 1.f}, 0.9f),
            arms(900, 2, 0.058f, 0.14f, 0.008f, 0.f, {0.46f, 0.94f, 0.97f}, {0.30f, 0.80f, 1.f}, 1.4f),
            as(arms(300, 2, 0.058f, 0.14f, 0.009f, 0.f, {0.25f, 0.80f, 0.85f}, {0.20f, 0.65f, 0.90f}, 2.3f), LookGas, 0.5f),
            as(arms(50, 2, 0.062f, 0.135f, 0.006f, 0.f, {0.85f, 1.f, 1.f}, {0.80f, 1.f, 1.f}), LookKnot),
            disc(300, 0.020f, 0.14f, 0.050f, 0.005f, {0.90f, 0.95f, 0.90f}, {0.60f, 0.85f, 0.90f}, 0.45f),
            as(arms(120, 2, 0.058f, 0.13f, 0.006f, -0.2f, kDarkDust, kDarkDust), LookDust),
        };
        v.push_back(s);
    }
    // 15. Fornax A (after NGC 1316): a giant merger remnant. A smooth, slightly flattened
    // cream body sits in a huge pale halo of shells and loops. Those are not drawn: they
    // are the stars of dwarf galaxies it keeps swallowing. Each dwarf falls in from far
    // out and is torn apart in the core; its stars then swing back out and stall at
    // their apocentres, the more energetic ones farther out and more slowly, so their
    // turning points pile up into sharp-edged shells on alternate sides of the galaxy,
    // more of them every time round. Debris that falls in straight makes shells; debris
    // with some sideways motion makes wide loops. A fresh dwarf arrives every few minutes.
    {
        SatSpec s{"Fornax A", 0.15f, 0.30f, 1.0f, 0.30f, 0.85f, 0.2f, 4.f, 0.03f, 0.06f, {0.25f, 0.85f, 0.46f}, 0.f, {}, {}};
        s.glows = {
            {0.f, 0.022f, 0.26f, {1.f, 0.95f, 0.84f}}, {0.f, 0.058f, 0.10f, {1.f, 0.91f, 0.78f}},
            {0.f, 0.130f, 0.065f, {0.95f, 0.90f, 0.84f}}, {0.f, 0.270f, 0.045f, {0.78f, 0.82f, 0.94f}},
            {0.f, 0.520f, 0.022f, {0.62f, 0.70f, 0.90f}},
        };
        const Vec3 cream{1.f, 0.93f, 0.80f}, ivory{0.96f, 0.93f, 0.88f};
        const Vec3 dwarf{0.86f, 0.90f, 1.f}, silver{0.70f, 0.76f, 0.90f};
        s.pops = {
            spheroid(1000, 0.045f, 0.17f, 1.0f, cream, ivory, 0.24f),
            as(spheroid(450, 0.050f, 0.17f, 1.0f, cream, ivory, 0.06f), LookGas, 2.4f),
            spheroid(500, 0.070f, 0.24f, 6.f, ivory, silver, 0.35f),
            as(spheroid(200, 0.080f, 0.26f, 6.f, ivory, silver, 0.6f), LookGas, 4.f),
            shells(2100, 0, 0.38f, 0.075f, 0.32f, 0.025f, 0.f, 50.f, dwarf, silver, 0.85f),
            as(shells(700, 0, 0.38f, 0.075f, 0.32f, 0.025f, 0.f, 50.f, dwarf, silver, 0.55f), LookGas, 3.2f),
            shells(1300, 1, 0.44f, 0.050f, 0.10f, 0.03f, 0.30f, 64.f, dwarf, silver, 0.8f),
            as(shells(450, 1, 0.44f, 0.050f, 0.10f, 0.03f, 0.30f, 64.f, dwarf, silver, 0.55f), LookGas, 3.2f),
        };
        v.push_back(s);
    }
    // 16. Ringed companion (after NGC 1317): a small, calm barred spiral circling Fornax A
    // just outside its body, wound so tightly that its arms close into a bright inner
    // ring around the bar and a fainter outer ring.
    {
        SatSpec s{"Ringed companion", 0.075f, 0.050f, 0.40f, 0.45f, 0.85f, 0.05f, 5.5f, 0.030f, 0.05f, {-0.55f, 0.70f, 0.45f}, 0.6f, {}, {}};
        s.glows = coreGlow(0.065f, 1.1f, {1.f, 0.95f, 0.84f}, {1.f, 0.88f, 0.70f}, {0.72f, 0.78f, 0.95f});
        s.pops = {
            spheroid(300, 0.005f, 0.020f, 1.2f, {1.f, 0.92f, 0.76f}, {1.f, 0.88f, 0.70f}),
            bar(200, 0.020f, 0.006f, {1.f, 0.90f, 0.72f}, {0.98f, 0.88f, 0.74f}, 0.9f),
            ring(700, 0.028f, 0.005f, 0.002f, {0.98f, 0.94f, 0.86f}, {0.90f, 0.90f, 0.96f}, 1.35f),
            as(ring(160, 0.028f, 0.006f, 0.002f, {1.f, 0.92f, 0.80f}, {0.92f, 0.90f, 0.95f}, 1.4f), LookGas, 0.45f),
            as(ring(14, 0.028f, 0.004f, 0.002f, {1.f, 0.66f, 0.76f}, {1.f, 0.66f, 0.76f}, 0.6f), LookKnot, 0.7f),
            disc(500, 0.010f, 0.075f, 0.030f, 0.004f, {0.96f, 0.92f, 0.86f}, {0.78f, 0.82f, 0.94f}, 0.6f),
            as(disc(160, 0.012f, 0.072f, 0.030f, 0.004f, {0.96f, 0.92f, 0.86f}, {0.70f, 0.76f, 0.95f}, 1.2f), LookGas, 0.8f),
            arms(600, 2, 0.032f, 0.070f, 0.005f, 0.f, {0.88f, 0.90f, 0.98f}, {0.74f, 0.80f, 0.98f}, 1.2f),
            ring(500, 0.068f, 0.006f, 0.003f, {0.80f, 0.85f, 0.98f}, {0.70f, 0.78f, 0.98f}, 1.1f),
            as(ring(200, 0.068f, 0.009f, 0.003f, {0.62f, 0.72f, 1.f}, {0.56f, 0.66f, 1.f}, 1.8f), LookGas, 0.5f),
        };
        s.parent = 14;
        v.push_back(s);
    }
    return v;
}

const std::vector<SatSpec>& specs() {
    static const std::vector<SatSpec> s = buildSpecs();
    return s;
}

// Orbits, one per satellite in the order above. Found by a numerical search for
// sets that keep a galaxy in view on each of three side-by-side screens as the
// camera circles; all are eccentric, most reach well beyond the central pair.
//                      apo     peri    incl     node    argApo  phase
const OrbitSpec kOrbits[kSatellites] = {
    {2.286f, 0.824f, +0.011f, 2.513f, 0.302f, 0.773f}, // Milky Way
    {1.948f, 0.499f, +0.074f, 2.253f, 5.874f, 0.040f}, // Whirlpool
    {1.833f, 0.463f, -0.016f, 1.190f, 4.656f, 0.257f}, // Sombrero
    {2.079f, 0.330f, -0.010f, 3.915f, 0.484f, 0.750f}, // Giant elliptical
    {1.809f, 0.236f, -0.127f, 0.706f, 0.883f, 0.727f}, // Ring galaxy
    {1.696f, 0.391f, +0.154f, 0.226f, 2.318f, 0.828f}, // Starburst
    {1.889f, 0.360f, -0.062f, 3.122f, 4.711f, 0.416f}, // Magellanic irregular
    {1.614f, 0.478f, -0.069f, 4.438f, 5.408f, 0.374f}, // Red spiral
    {1.062f, 0.409f, -0.097f, 5.073f, 2.179f, 0.688f}, // Green pea
    {1.700f, 0.333f, -0.145f, 1.207f, 5.586f, 0.846f}, // Lavender spiral
    {1.764f, 0.366f, -0.056f, 0.281f, 6.159f, 0.155f}, // Needle
    {1.629f, 0.481f, +0.040f, 0.165f, 0.773f, 0.340f}, // Polar ring
    {1.348f, 0.583f, -0.076f, 2.410f, 5.774f, 0.102f}, // Rose dwarf
    {2.151f, 0.341f, +0.214f, 0.610f, 4.674f, 0.551f}, // Turquoise barred spiral
    // Fornax A stays out on the edge of the group: a close pass through the middle
    // would strip its companion and its outer shells away for good.
    {2.400f, 1.700f, +0.120f, 1.950f, 3.600f, 0.300f}, // Fornax A
    // The companion's orbit is about Fornax A instead (distances from it, phase unused);
    // it runs against Fornax A's own orbit, which keeps it bound through the tide.
    {0.340f, 0.300f, +2.600f, 0.700f, 0.000f, 0.000f}, // Ringed companion
};

inline Vec3 centralAcc(Vec3 p) {
    float r2 = lenSq(p) + kCentralSoft * kCentralSoft;
    return p * (-kG * kCentralMass / (r2 * std::sqrt(r2)));
}
inline float centralPotential(float r) {
    return -kG * kCentralMass / std::sqrt(r * r + kCentralSoft * kCentralSoft);
}

// Gravity of a satellite at offset d from its centre: Plummer spheroid + Miyamoto-Nagai disc.
inline Vec3 hostAccRel(const GalaxyBody& g, Vec3 d) {
    float r2 = lenSq(d);
    float b2 = r2 + g.bulgeScale * g.bulgeScale;
    Vec3 acc = d * (-kG * g.massBulge / (b2 * std::sqrt(b2)));
    if (g.massDisc > 0.f) {
        float z = dot(d, g.normal);
        Vec3 dPerp = d - g.normal * z;
        float s = std::sqrt(z * z + g.discC * g.discC);
        float B = g.discA + s;
        float D2 = lenSq(dPerp) + B * B;
        float f = -kG * g.massDisc / (D2 * std::sqrt(D2));
        acc += dPerp * f + g.normal * (f * (B / s) * z);
    }
    return acc;
}
inline Vec3 hostAcc(const GalaxyBody& g, Vec3 p) { return hostAccRel(g, p - g.pos); }
// Potential of a satellite's spheroid alone, for setting up orbits about it.
inline float bulgePotential(const GalaxyBody& g, float r) {
    return -kG * g.massBulge / std::sqrt(r * r + g.bulgeScale * g.bulgeScale);
}

inline float hash01(int a, int b) {
    uint32_t x = uint32_t(a) * 0x9E3779B1u ^ (uint32_t(b) + 0x7F4A7C15u) * 0x85EBCA6Bu;
    x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
    return float(x & 0x00FFFFFFu) * (1.f / 16777216.f);
}
} // namespace

const char* SimEngine::galaxyName(int i) {
    if (i == 0) return "Golden primary";
    if (i == 1) return "White companion";
    if (i >= kMainGalaxies && i < kGalaxies) return specs()[i - kMainGalaxies].name;
    return "";
}

int SimEngine::satelliteParticleCount() const {
    int n = 0;
    for (const SatSpec& s : specs())
        for (const PopSpec& p : s.pops) n += p.count;
    return n;
}

int SimEngine::satelliteGlowCount() const {
    int n = 0;
    for (const SatSpec& s : specs()) n += int(s.glows.size());
    return n;
}

void SimEngine::initSatellites() {
    const auto& all = specs();
    const bool debug = std::getenv("GALAXY_DEBUG") != nullptr;
    for (int i = 0; i < kSatellites; ++i) {
        const SatSpec& s = all[i];
        GalaxyBody& g = m_gal[kMainGalaxies + i];
        g.massBulge   = s.mass * s.bulgeFrac;
        g.massDisc    = s.mass * (1.f - s.bulgeFrac);
        g.bulgeScale  = s.bulgeScale * s.radius;
        g.discA       = s.discA * s.radius;
        g.discC       = s.discC * s.radius;
        g.discRadius  = s.radius;
        g.wobbleOmega = 0.f;
        g.torqueGain  = s.torque;
        g.clock       = 0.f;
        g.normal      = normalize(s.spin);
        g.angMomDir   = g.normal;
        g.basisU      = Vec3{1.f, 0.f, 0.f};
        updateBases(g);
        // Bars and arms turn with the stars at the pattern radius.
        g.patternOmega = circularSpeed(g, s.patternR) / s.patternR;
        g.patternAngle = std::fmod(1.9f * float(i + 1), kTau);

        // Orbit about the barycentre, set up at apocentre from the two turning
        // points: they fix the energy and the angular momentum in the central potential.
        // A satellite that rides another is set up the same way about its parent
        // (which comes earlier in the list), in the parent's own potential.
        const OrbitSpec& o = kOrbits[i];
        const GalaxyBody* parent = s.parent >= 0 ? &m_gal[kMainGalaxies + s.parent] : nullptr;
        auto pot = [&](float r) { return parent ? bulgePotential(*parent, r) : centralPotential(r); };
        const float L = std::sqrt(2.f * (pot(o.apo) - pot(o.peri))
                                  / (1.f / (o.peri * o.peri) - 1.f / (o.apo * o.apo)));
        const Vec3 ex{std::cos(o.node), 0.f, std::sin(o.node)};
        const Vec3 ez{-std::sin(o.node), 0.f, std::cos(o.node)};
        const Vec3 e2 = ez * std::cos(o.incl) + Vec3{0.f, 1.f, 0.f} * std::sin(o.incl);
        const Vec3 a = ex * std::cos(o.argApo) + e2 * std::sin(o.argApo);
        const Vec3 b = ex * (-std::sin(o.argApo)) + e2 * std::cos(o.argApo);
        Vec3 pos = a * o.apo;
        Vec3 vel = b * (L / o.apo);
        if (parent) {
            g.pos = parent->pos + pos;
            g.vel = parent->vel + vel;
            if (debug) {
                std::fprintf(stderr, "[galaxy] %-24s orbits %s at %.2f-%.2f\n", s.name,
                             all[s.parent].name, o.peri, o.apo);
            }
            continue;
        }

        // Measure the radial period (apocentre to apocentre), then run the orbit
        // forward to its starting phase.
        const float dt = 0.01f;
        float period = 0.f;
        {
            Vec3 p = pos, w = vel;
            float rPrev = o.apo;
            bool outbound = false;
            for (int k = 0; k < 60000; ++k) {
                w += centralAcc(p) * dt;
                p += w * dt;
                period += dt;
                const float r = len(p);
                if (!outbound && r > rPrev) outbound = true;      // passed pericentre
                else if (outbound && r < rPrev) break;            // back at apocentre
                rPrev = r;
            }
        }
        const int lead = int(o.phase * period / dt);
        for (int k = 0; k < lead; ++k) {
            vel += centralAcc(pos) * dt;
            pos += vel * dt;
        }
        g.pos = pos;
        g.vel = vel;

        if (debug) {
            const float outer = circularSpeed(g, s.radius);
            std::fprintf(stderr, "[galaxy] %-24s apo %.2f peri %.2f  orbit %5.1f min  pattern turn %5.1f s  rim turn %5.1f s  rim speed %.3f\n",
                         s.name, o.apo, o.peri, period / 0.095f / 60.f, kTau / g.patternOmega / 0.095f,
                         kTau * s.radius / outer / 0.095f, outer);
        }
    }
}

void SimEngine::spawnSatelliteParticles(int first) {
    const auto& all = specs();
    int idx = first;
    for (int i = 0; i < kSatellites; ++i) {
        for (int j = 0; j < int(all[i].pops.size()); ++j) {
            for (int k = 0; k < all[i].pops[j].count; ++k) {
                SimParticle& p = m_particles[idx++];
                p.home = uint8_t(kMainGalaxies + i);
                p.pop = uint8_t(j);
                spawnSat(p, true);
            }
        }
    }
}

void SimEngine::initSatelliteGlows(int first) {
    const auto& all = specs();
    int idx = first;
    for (int i = 0; i < kSatellites; ++i) {
        int layer = 0;
        for (const GlowSpec& gl : all[i].glows) {
            SimParticle& p = m_particles[idx++];
            p.kind = KindCoreGlow;
            p.home = uint8_t(kMainGalaxies + i);
            p.seed = float(layer + i);
            p.aux = gl.along;
            p.size = gl.size;
            p.baseAlpha = gl.alpha;
            p.sharpness = (layer == 0) ? 5.0f : 3.2f;
            p.absorb = 0.f;
            p.r = gl.col.x; p.g = gl.col.y; p.b = gl.col.z;
            ++layer;
        }
    }
    updateSatelliteGlows();
}

void SimEngine::updateSatelliteGlows() {
    for (int i = m_firstGlow + kMainGlows; i < int(m_particles.size()); ++i) {
        SimParticle& p = m_particles[i];
        const GalaxyBody& g = m_gal[p.home];
        Vec3 offset{};
        if (p.aux != 0.f) {
            offset = (g.basisU * std::cos(g.patternAngle) + g.basisV * std::sin(g.patternAngle)) * p.aux;
        }
        p.pos = g.pos + offset;
        p.vel = g.vel;
    }
}

// Give a satellite particle a fresh birth in its population.
void SimEngine::spawnSat(SimParticle& p, bool initial) {
    const int gi = p.home;
    const SatSpec& s = specs()[gi - kMainGalaxies];
    const PopSpec& pop = s.pops[p.pop];
    const GalaxyBody& g = m_gal[gi];

    auto gauss = [&]() { return randSigned() + randSigned() + randSigned(); }; // ~ unit normal
    auto omega = [&](float r) { r = std::max(r, 1e-4f); return circularSpeed(g, r) / r; };
    auto inPlane = [&](float r, float angle, float z) {
        return (g.basisU * std::cos(angle) + g.basisV * std::sin(angle)) * r + g.normal * z;
    };
    // Circular motion about the spin axis at the star's own radius.
    auto circular = [&](Vec3 rel) {
        float z = dot(rel, g.normal);
        Vec3 flat = rel - g.normal * z;
        float r = len(flat);
        if (r < 1e-5f) return Vec3{};
        return cross(g.normal, flat) * omega(r);
    };

    Vec3 rel{}, vel{};
    float t = rand01();   // 0 = inner colour, 1 = outer colour
    float life = pop.lifeMin + (pop.lifeMax - pop.lifeMin) * rand01();
    // A star on the pattern shears away from it at the difference between its own
    // angular speed and the pattern's, so it lives only until it has drifted about
    // 0.7 rad; then it is reborn back on the pattern.
    auto patternLife = [&](float r) {
        float drift = std::fabs(omega(r) - g.patternOmega);
        float l = clampf(0.7f / std::max(drift, 1e-3f), pop.lifeMin, pop.lifeMax);
        return l * (0.75f + 0.5f * rand01());
    };

    switch (pop.kind) {
    case PopDisc: {
        float r = pop.rMax;
        if (pop.scale > 0.f) {
            // Exponential disc: surface density ~ exp(-r / h)
            for (int k = 0; k < 8; ++k) {
                r = -pop.scale * std::log(std::max(1e-6f, rand01() * rand01()));
                if (r >= pop.rMin && r <= pop.rMax) break;
            }
            r = clampf(r, pop.rMin, pop.rMax);
        } else {
            r = std::sqrt(pop.rMin * pop.rMin + rand01() * (pop.rMax * pop.rMax - pop.rMin * pop.rMin));
        }
        rel = inPlane(r, rand01() * kTau, pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = circular(rel) * (0.97f + 0.06f * rand01());
        t = (r - pop.rMin) / std::max(1e-4f, pop.rMax - pop.rMin);
        break;
    }
    case PopArm: {
        int arm = std::min(pop.n - 1, int(rand01() * float(pop.n)));
        float r = pop.rMin + (pop.rMax - pop.rMin) * std::pow(rand01(), 1.15f);
        // Trailing logarithmic spiral, rotating rigidly with the pattern
        float ridge = g.patternAngle + pop.phase + kTau * float(arm) / float(pop.n)
                    - s.pitchK * std::log(r / s.r0);
        float angle = ridge + pop.scale * gauss() / r;
        rel = inPlane(r, angle, pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = circular(rel);
        t = (r - pop.rMin) / std::max(1e-4f, pop.rMax - pop.rMin);
        life = patternLife(r);
        break;
    }
    case PopBar: {
        float along = pop.rMax * randSigned();
        float across = pop.rMin * 0.6f * gauss() * (1.f - 0.45f * std::fabs(along) / pop.rMax);
        float ang = g.patternAngle + pop.phase;
        Vec3 ax = g.basisU * std::cos(ang) + g.basisV * std::sin(ang);
        Vec3 ay = cross(g.normal, ax);
        rel = ax * along + ay * across + g.normal * (pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = circular(rel);
        t = std::fabs(along) / pop.rMax;
        life = patternLife(std::max(0.3f * pop.rMax, std::sqrt(along * along + across * across)));
        break;
    }
    case PopSpheroid: {
        // Hernquist-like radial profile; each star gets its own orbital plane,
        // scattered around the galaxy's (a large scatter makes the swarm round).
        float r = pop.rMax;
        for (int k = 0; k < 8; ++k) {
            float q = std::sqrt(rand01());
            r = pop.rMin * q / std::max(1e-3f, 1.f - q);
            if (r <= pop.rMax) break;
        }
        r = clampf(r, 0.15f * pop.rMin, pop.rMax);
        Vec3 tilt{randSigned(), randSigned(), randSigned()};
        Vec3 n = normalize(g.normal + tilt * pop.scale);
        Vec3 e1 = normalize(cross(n, std::fabs(n.x) < 0.8f ? Vec3{1.f, 0.f, 0.f} : Vec3{0.f, 1.f, 0.f}));
        Vec3 e2 = cross(n, e1);
        float ang = rand01() * kTau;
        Vec3 radial = e1 * std::cos(ang) + e2 * std::sin(ang);
        Vec3 tangent = e2 * std::cos(ang) - e1 * std::sin(ang);
        // Half the stars counter-rotate when the swarm is round: pressure, not spin, holds it up
        float sense = (pop.scale > 2.5f && rand01() < 0.5f) ? -1.f : 1.f;
        float vc = circularSpeed(g, r);
        rel = radial * r;
        vel = tangent * (sense * vc * (0.60f + 0.38f * rand01())) + radial * (vc * 0.30f * randSigned());
        t = r / pop.rMax;
        break;
    }
    case PopRing: {
        float r = std::max(0.2f * pop.rMin, pop.rMin + pop.rMax * 0.5f * gauss());
        rel = inPlane(r, rand01() * kTau, pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = circular(rel);
        break;
    }
    case PopPolarRing: {
        // A ring circling over the poles: its plane holds the spin axis
        float r = std::max(0.2f * pop.rMin, pop.rMin + pop.rMax * 0.5f * gauss());
        float ang = rand01() * kTau;
        Vec3 radial = g.normal * std::cos(ang) + g.basisV * std::sin(ang);
        Vec3 tangent = g.basisV * std::cos(ang) - g.normal * std::sin(ang);
        rel = radial * r + g.basisU * (pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = tangent * (circularSpeed(g, r) * 0.97f);
        break;
    }
    case PopClump: {
        // Star-forming clumps: each centre rides a circular orbit, its stars are born around it
        int c = std::min(pop.n - 1, int(rand01() * float(pop.n)));
        float rc = pop.rMin + (pop.rMax - pop.rMin) * hash01(gi, c);
        float ang = kTau * hash01(gi + 31, c) + omega(rc) * g.clock;
        rel = inPlane(rc, ang, 0.f)
            + g.basisU * (pop.scale * 0.6f * gauss()) + g.basisV * (pop.scale * 0.6f * gauss())
            + g.normal * (pop.thick * 0.5f * (randSigned() + randSigned()));
        vel = circular(rel);
        t = hash01(gi + 77, c);
        break;
    }
    case PopShell: {
        // Debris of a swallowed dwarf. Dwarfs arrive one per epoch; the clock is
        // staggered per stream so two streams do not renew together. The dwarf is let
        // go almost at rest at releaseR, in a direction fixed for that epoch, and each
        // star's state now is found by following its orbit in this galaxy's own
        // gravity from the moment of release. From here on the live physics, tide and
        // all, carries it.
        const float epochLen = pop.epoch;
        const float clock = g.clock + epochLen * (0.62f - 0.17f * float(pop.n));
        const int epochIndex = int(std::floor(clock / epochLen));
        const float since = clock - float(epochIndex) * epochLen;
        // A new dwarf takes the place of the last one's debris gradually: the old
        // stars die off over the first part of the epoch, then are reborn in the new one.
        const int key = gi * 131 + pop.n * 17;
        const float u = 2.f * hash01(key, epochIndex) - 1.f;
        const float phi = kTau * hash01(key + 1, epochIndex);
        const float sq = std::sqrt(std::max(0.f, 1.f - u * u));
        const Vec3 axis = normalize(g.basisU * (sq * std::cos(phi)) + g.basisV * (sq * std::sin(phi)) + g.normal * u);
        Vec3 side = cross(axis, std::fabs(axis.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f});
        side = rotateAround(normalize(side), axis, kTau * hash01(key + 2, epochIndex));
        const float vc = circularSpeed(g, pop.releaseR);
        // The dwarf is already drawn out along its line of fall, so its stars start
        // at different depths in the potential: that spread of orbital energy is what
        // lets the shells separate. Across the line it spans a cone of 'cone' radians.
        const Vec3 across = cross(axis, side);
        Vec3 q = axis * (pop.releaseR + pop.releaseSize * randSigned())
               + (side * gauss() + across * gauss()) * (0.58f * pop.cone * pop.releaseR);
        // Each star's own random motion is along its own radius: any sideways motion
        // is angular momentum, which turns its orbit a few degrees on every pass
        // through the core and fans the shells out after a few wraps.
        const Vec3 out = normalize(q);
        Vec3 w = side * (pop.spin * vc) + out * (gauss() * pop.sigma * vc * 0.58f)
               + Vec3{gauss(), gauss(), gauss()} * (pop.sigma * vc * 0.02f);
        // Kick-drift like the live step, but coarser: this only places the star.
        const float h = 0.02f;
        const int steps = int(since / h);
        for (int k = 0; k < steps; ++k) {
            w += hostAccRel(g, q) * h;
            q += w * h;
        }
        const float rest = since - float(steps) * h;
        w += hostAccRel(g, q) * rest;
        q += w * rest;
        rel = q;
        vel = w;
        t = since / epochLen;
        life = (epochLen - since) + 0.22f * epochLen * rand01();
        p.fadeIn = clampf(1.2f / life, 0.01f, 0.4f);
        p.fadeOut = clampf(1.f - 2.5f / life, 0.4f, 0.98f);
        break;
    }
    case PopPlume: {
        // Gas blown out along the poles
        float sgn = rand01() < 0.5f ? -1.f : 1.f;
        Vec3 dir = normalize(g.normal * sgn + (g.basisU * randSigned() + g.basisV * randSigned()) * 0.22f);
        rel = dir * (0.004f + 0.006f * rand01());
        vel = dir * (pop.scale * (0.55f + 0.6f * rand01()));
        break;
    }
    }

    p.pos = g.pos + rel;
    p.vel = g.vel + vel;
    p.lobe = pop.kind == PopShell ? kLobeDebris : 0;
    p.seed = rand01();
    p.maxAge = life;
    p.age = (initial && pop.kind != PopShell) ? rand01() * life : 0.f;
    p.minGoldDist = 9.f;
    if (pop.kind == PopShell) {
        // Already in place when the scene starts; otherwise fade in where reborn.
        if (initial) p.fadeIn = 1e-3f;
    } else {
        p.fadeIn = pop.fadeIn;
        p.fadeOut = pop.fadeOut;
    }

    Vec3 col = mix3(pop.colA, pop.colB, clampf(t + 0.35f * randSigned(), 0.f, 1.f));
    p.r = col.x; p.g = col.y; p.b = col.z;
    p.absorb = 0.f;
    switch (pop.look) {
    case LookStar: {
        float rare = std::pow(rand01(), 13.f);
        p.kind = KindSatStar;
        p.size = (0.00115f + 0.0012f * std::pow(rand01(), 3.f) + 0.0021f * rare) * pop.size;
        p.baseAlpha = (0.20f + 0.30f * std::pow(rand01(), 2.2f) + 0.40f * rare) * pop.alpha;
        p.sharpness = 9.5f;
        break;
    }
    case LookKnot:
        p.kind = KindSatStar;
        // A star-forming region: reads as an oversized, saturated star
        p.size = (0.0019f + 0.0019f * rand01()) * pop.size;
        p.baseAlpha = (0.42f + 0.30f * rand01()) * pop.alpha;
        p.sharpness = 7.0f;
        break;
    case LookGas:
        p.kind = KindSatCloud;
        p.size = (0.008f + 0.009f * rand01()) * pop.size;
        p.baseAlpha = (0.022f + 0.022f * rand01()) * pop.alpha;
        p.sharpness = 3.2f;
        break;
    case LookDust:
        p.kind = KindSatCloud;
        p.size = (0.006f + 0.006f * rand01()) * pop.size;
        p.baseAlpha = (0.20f + 0.16f * rand01()) * pop.alpha;
        p.sharpness = 3.2f;
        p.absorb = 0.78f;
        p.r = pop.colA.x; p.g = pop.colA.y; p.b = pop.colA.z;
        break;
    }
}

void SimEngine::stepSatellites(float dt) {
    // Bodies: fall around the barycentre in the central potential. The same
    // kick-then-drift step as their stars, so a galaxy and its stars stay together.
    // A satellite that rides another also falls toward it; every pull is taken
    // from where the bodies were before this step.
    const auto& all = specs();
    float escape2[kGalaxies] = {};
    int parentOf[kGalaxies];
    Vec3 bodyAcc[kGalaxies];
    for (int i = 0; i < kGalaxies; ++i) parentOf[i] = -1;
    for (int i = kMainGalaxies; i < kGalaxies; ++i) {
        const int par = all[i - kMainGalaxies].parent;
        parentOf[i] = par >= 0 ? kMainGalaxies + par : -1;
        bodyAcc[i] = centralAcc(m_gal[i].pos);
        if (parentOf[i] >= 0) bodyAcc[i] += hostAcc(m_gal[parentOf[i]], m_gal[i].pos);
    }
    for (int i = kMainGalaxies; i < kGalaxies; ++i) {
        GalaxyBody& g = m_gal[i];
        g.vel += bodyAcc[i] * dt;
        g.pos += g.vel * dt;

        // The central tide pulls on the flattened disc and tips its spin axis a
        // little on every close pass (quadrupole torque, as for the main pair).
        if (g.torqueGain > 0.f) {
            float d2 = lenSq(g.pos) + kCentralSoft * kCentralSoft;
            float invR5 = 1.f / (d2 * d2 * std::sqrt(d2));
            float nr = dot(g.normal, g.pos);
            Vec3 tau = cross(g.normal, g.pos) * (g.torqueGain * kG * kCentralMass * nr * invR5);
            Vec3 nNew = normalize(g.normal + cross(tau, g.normal) * dt);
            Vec3 axis = cross(g.normal, nNew);
            float sinA = len(axis);
            if (sinA > 1e-7f) {
                g.basisU = rotateAround(g.basisU, axis * (1.f / sinA), std::asin(clampf(sinA, 0.f, 1.f)));
            }
            g.normal = nNew;
            g.angMomDir = nNew;
            updateBases(g);
        }

        g.patternAngle += g.patternOmega * dt;
        if (g.patternAngle > kTau) g.patternAngle -= kTau;
        g.clock += dt;

        float esc = std::max(0.30f, 3.5f * g.discRadius);
        escape2[i] = esc * esc;
    }

    // Stars and clouds: own galaxy's gravity plus the same central field the galaxy feels.
    for (int i = m_firstSat; i < m_firstGlow; ++i) {
        SimParticle& p = m_particles[i];
        p.age += dt;
        if (p.age >= p.maxAge) {
            spawnSat(p, false);
            continue;
        }
        const GalaxyBody& g = m_gal[p.home];
        Vec3 acc = hostAcc(g, p.pos) + centralAcc(p.pos);
        if (parentOf[p.home] >= 0) acc += hostAcc(m_gal[parentOf[p.home]], p.pos);
        p.vel += acc * dt;
        p.pos += p.vel * dt;
        // Stripped far from home: recycle into a newborn
        if (lenSq(p.pos - g.pos) > escape2[p.home]) spawnSat(p, false);
    }
}
