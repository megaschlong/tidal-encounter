#version 440
// SPDX-License-Identifier: MIT
//
// Window nebulae: glowing gas and dust around a window's two button groups,
// spilling over its top edge and down its free sides (see sim/WindowNebula.h).
// It continues the Strömgren decoration's own gas, which fades to nothing at
// the top edge of its see-through title bar, so it uses the same light model:
// each button is a source whose light falls off as 1 / (1 + d^2 / 225)^1.25
// (the decoration's Field::eval), the same weights and the same colour ramp.
//
// What makes it gas rather than a shape: the light only sets how dense the
// gas may be. Where it is dense the noise is all filled in; where it thins out
// only the peaks of the noise survive, so the plume breaks up into ragged
// wisps and grains that die away on their own. The envelopes that guarantee
// exactly zero at the spill limits are wider than where the gas visibly ends
// and fade with zero slope at both ends, so none of them shows as a line.
// Output is premultiplied: the gas adds light, the dust (alpha) darkens what
// is behind it.
layout(location=0) in vec2 vLocal;
layout(location=1) in vec4 vWin;
layout(location=2) in vec4 vReach;
layout(location=0) out vec4 fragColor;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float glow;    // emission strength: setting x brightness x sound
    float dust;    // dust opacity scale
    float swell;   // extra reach from the sound (fraction)
    vec4 driftA;   // noise offsets, in texture units, from the simulation clock
    vec4 driftB;
};
layout(binding=1) uniform sampler2D noiseTex; // three channels of tileable fBm

// Must match sim/WindowNebula.cpp (and Strömgren's Metrics: 36 px bar, buttons
// on a 36 px pitch starting 6 px from the frame edge)
const float BAR = 36.0;
const float TOP = 64.0;
const float DOWN = 120.0;
const float LEFT = 78.0;    // left group: menu, on-all-desktops
const float RIGHT = 150.0;  // right group: help, minimize, maximize, close
const float TAIL_L = 220.0;
const float TAIL_R = 260.0;
const float SCALE = 300.0;  // pixels per noise tile

// Palette (work/stellar-decoration/SPEC.md, as Strömgren's render.cpp uses it)
const vec3 BLUE     = vec3(0.812, 0.878, 1.000); // #CFE0FF
const vec3 TEAL     = vec3(0.435, 0.788, 0.812); // #6FC9CF
const vec3 VIOLET   = vec3(0.557, 0.447, 0.847); // #8E72D8
const vec3 ROSE     = vec3(0.847, 0.416, 0.573); // #D86A92
const vec3 MAROON   = vec3(0.588, 0.184, 0.235); // hue of #5A1C24; the field sets the brightness
const vec3 DUSTC    = vec3(0.020, 0.012, 0.024); // the decoration's dust colour
const vec3 CLOSEGAS = vec3(0.980, 0.627, 0.329); // amber of the close star's gas
const vec3 GOLD     = vec3(0.910, 0.714, 0.353); // #E8B65A
const vec3 YOUNG    = vec3(0.808, 0.878, 1.000); // escaped stars, active
const vec3 OLD      = vec3(1.000, 0.812, 0.604); // ... inactive
const vec3 SALMON   = vec3(1.000, 0.871, 0.706); // ... beside the close star

// One light source: the decoration's soft-cored power law, and a wider halo
// that carries the faint outer gas
void source(vec2 q, float x, float wgt, float a2, float r2, inout float F, inout float Hs) {
    vec2 d = q - vec2(x, 0.0);
    float d2 = dot(d, d);
    F += wgt / pow(1.0 + d2 / a2, 1.25);
    Hs += wgt / (1.0 + d2 / r2);
}

// Hash without sine (precise for large cell indices on any GPU)
float hash(vec2 c) {
    vec3 p3 = fract(vec3(c.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

struct Noise {
    vec2 q, q2;          // broad swirl and a finer, ragged warp (-0.5 .. 0.5)
    float n1, n2, n3;    // clumps, strands, grain (0 .. 1)
};

// The noise at s pixels from the anchoring corner. Uses explicit mip level
// computed in uniform control flow so discarded pixels and unblended window
// sides skip unused texture reads completely (5 reads instead of 10 on normal windows).
Noise noiseAt(vec2 s, vec2 sd, float baseLod) {
    Noise n;
    vec2 uv = s / SCALE + sd;
    n.q  = textureLod(noiseTex, uv * 0.45 + driftA.xy, max(baseLod - 1.152, 0.0)).rg - 0.5;
    n.q2 = textureLod(noiseTex, uv * 1.7 + 0.5 * n.q + driftA.zw, max(baseLod + 0.766, 0.0)).rg - 0.5;
    n.n1 = textureLod(noiseTex, uv + 0.8 * n.q + 0.3 * n.q2 + driftB.xy, max(baseLod, 0.0)).b;
    n.n2 = textureLod(noiseTex, uv * 3.1 + 1.1 * n.q2 + driftB.zw, max(baseLod + 1.632, 0.0)).g;
    n.n3 = textureLod(noiseTex, uv * 5.3 - 0.6 * n.q2 + driftB.yx, max(baseLod + 2.406, 0.0)).r;
    return n;
}

void main() {
    vec2 p = vLocal;
    // Uniform-flow screen-space mip level for the 256x256 tileable noise texture.
    float pxStep = max(length(dFdx(p)), length(dFdy(p)));
    float baseLod = log2(max(pxStep * (256.0 / SCALE), 1e-4));
    float y = p.y;
    float w = vWin.x;
    bool lit = vWin.y > 0.5;
    float gL = mod(vWin.w, 2.0);
    float gR = step(1.5, vWin.w);
    float mid = 0.5 * w;
    bool leftHalf = p.x < mid;
    float sw = 1.0 + swell;

    // Distance in from each side and from the nearer one (negative outside),
    // and the reach on this half: out from the side (px), above the top (fraction)
    float xl = p.x, xr = w - p.x;
    float x = min(xl, xr);
    float sideMax = (leftHalf ? vReach.x : vReach.y) * sw;
    float topFree = leftHalf ? vReach.z : vReach.w;
    // Outside even the largest reach, or under the window itself: discard immediately
    // before doing button-light math or texture fetches.
    if (x < -sideMax || y < -TOP * sw * topFree - 0.5 || (y > BAR && x > 0.0)) discard;

    // ---- light from the buttons (y = 18 is the button row). Above the bar
    // vertical distance counts for less and less, so the gas rises. Each
    // group's gas ends exactly where its quad ends along the bar.
    float dy = (y - 18.0) * mix(1.0, 0.6, 1.0 - smoothstep(-40.0, 10.0, y));
    float eL = max(0.0, xl - LEFT), eR = max(0.0, xr - RIGHT);
    float cutL = gL * (1.0 - smoothstep(0.55 * TAIL_L, TAIL_L, eL));
    float cutR = gR * (1.0 - smoothstep(0.55 * TAIL_R, TAIL_R, eR));
    if (cutL + cutR <= 0.0) discard;
    float a2 = lit ? 225.0 : 150.0;
    float r2 = lit ? 1100.0 : 600.0;
    float FL = 0.0, HL = 0.0, FR = 0.0, HR = 0.0, Fc = 0.0;
    if (cutL > 0.0) {
        // (a little stronger than the decoration's 0.55, or a corner with only
        // two buttons would hardly show)
        source(vec2(xl, dy), 24.0, 0.7, a2, r2, FL, HL);   // window menu
        source(vec2(xl, dy), 60.0, 0.7, a2, r2, FL, HL);   // on all desktops
    }
    if (cutR > 0.0) {
        source(vec2(xr, dy), 24.0, 1.0, a2, r2, FR, HR);   // close
        Fc = FR * cutR;
        source(vec2(xr, dy), 60.0, 0.9, a2, r2, FR, HR);   // maximize
        source(vec2(xr, dy), 96.0, 0.9, a2, r2, FR, HR);   // minimize
        source(vec2(xr, dy), 132.0, 0.7, a2, r2, FR, HR);  // help
    }
    float F = FL * cutL + FR * cutR;
    float Fs = 1.0 - exp(-1.5 * F);           // 0..1, as the decoration's
    float fc = F > 1e-5 ? Fc / F : 0.0;       // share of the close star's light
    float Hs = 0.75 * HL * cutL + 0.32 * HR * cutR; // about 1 beside a group
    float gx = clamp(exp(-eL * eL / 3000.0) * gL + exp(-eR * eR / 3000.0) * gR, 0.0, 1.0); // 1 over a group
    // A faint tail along the top edge, as the decoration's (0.22 / 0.30)
    // (only along the bar: beside it the light alone sets the shape)
    float tail = (0.20 * exp(-eL / 110.0) * cutL + 0.26 * exp(-eR / 150.0) * cutR) * exp(-abs(y - 4.0) / 18.0)
               * smoothstep(-16.0, 36.0, x);
    // A soft lobe around each free top corner, so the glow wraps round it and
    // runs a little way down the side instead of stopping at the frame edge
    // (round contours, centred on the corner)
    float freeSide = clamp(sideMax / 20.0, 0.0, 1.0);
    float ly = (y - 14.0) * (y > 14.0 ? 0.8 : 1.0);
    float lobe = freeSide / (1.0 + (x * x + ly * ly) / 600.0);
    float D = 0.8 * Fs + 0.35 * Hs + tail + 0.3 * lobe;

    // ---- noise, anchored to the left corner for the left group and to the
    // right corner for the right one, so resizing does not reshuffle it; the
    // two meet in the middle of a short bar
    vec2 seed = vec2(fract(vWin.z * 7.31), fract(vWin.z * 3.17));
    float blend = smoothstep(mid - 40.0, mid + 40.0, p.x);
    Noise nz;
    if (blend <= 0.0) {
        nz = noiseAt(p, seed, baseLod);
    } else if (blend >= 1.0) {
        nz = noiseAt(vec2(p.x - w, p.y), seed + 0.5, baseLod);
    } else {
        Noise na = noiseAt(p, seed, baseLod);
        Noise nb = noiseAt(vec2(p.x - w, p.y), seed + 0.5, baseLod);
        nz.q = mix(na.q, nb.q, blend);
        nz.q2 = mix(na.q2, nb.q2, blend);
        nz.n1 = mix(na.n1, nb.n1, blend);
        nz.n2 = mix(na.n2, nb.n2, blend);
        nz.n3 = mix(na.n3, nb.n3, blend);
    }
    vec2 q = nz.q, q2 = nz.q2;
    float n1 = nz.n1, n2 = nz.n2, n3 = nz.n3;
    // Bends the limits to 0.55 .. 1 of their nominal size, on a scale of tens
    // of pixels so even a short stretch of a limit is not straight
    float k = 0.55 + 0.45 * clamp(0.5 + 1.3 * q2.x + 0.9 * (n1 - 0.5), 0.0, 1.0);

    // ---- envelopes, each exactly zero at its limit with zero slope there
    float sideR = sideMax * k;                                   // out from the side
    float topR = TOP * sw * topFree * k * mix(0.55, 1.0, gx);   // above the top
    float downR = DOWN * sw * k * step(0.5, sideMax);           // down a free side
    float ox = max(-x, 0.0), oy = max(-y, 0.0), ob = max(y - BAR, 0.0);
    vec3 rr = vec3(ox / max(sideR, 1e-3), oy / max(topR, 1e-3), ob / max(downR, 1e-3));
    float r = length(rr);
    float env = r < 1.0 ? (1.0 - r * r) * (1.0 - r * r) : 0.0;
    // Toward a side that faces a neighbour (little or no reach) and toward a
    // top that faces one, the gas thins out inside the bar instead, so it
    // never stops at the frame edge
    // (bent by the noise and leaning away from the side as it rises, so even
    // this soft fade has no straight outline)
    float inW = (14.0 + 22.0 * k) + 0.5 * oy;
    env *= mix(smoothstep(0.0, inW, x - 6.0 * n1), 1.0, freeSide);
    env *= mix(smoothstep(-topR, 8.0 + 12.0 * k, y - 4.0 * n1), 1.0, topFree);
    // Under the bar the decoration takes over: less of the wallpaper's own gas
    env *= mix(1.0, 0.55, smoothstep(6.0, 32.0, y));
    if (env <= 0.0) discard;

    // ---- texture: a soft body of glow that carries the plume across the
    // bar's edge, and wisps: dense gas is all filled in, thin gas keeps only
    // the peaks of the noise, so the plume breaks up as it dies away
    float ridge = 1.0 - abs(2.0 * n2 - 1.0);
    float strand = ridge * ridge * ridge * ridge * smoothstep(0.3, 0.75, n1 + 0.35 * (n3 - 0.5));
    float nv = 0.6 * n1 + 0.25 * n2 + 0.15 * n3 + 0.3 * strand;
    float De = D * env;
    float body = De * (0.45 + 0.75 * n1) * (0.8 + 0.4 * n3);
    float th = 0.95 - 1.5 * De;               // erosion threshold rises as the gas thins
    float wisp = De * smoothstep(th, th + 0.5, nv) * (0.4 + 1.0 * strand);
    float gas = 0.55 * body + 0.8 * wisp;
    // Soft tone curve: brightest by the clusters, no flat plateaus
    float I = 0.62 * (1.0 - exp(-1.6 * gas));

    // ---- colour by closeness to the clusters, as the decoration's gas:
    // maroon at the limit, rose, violet, blue-white beside the clusters,
    // cerulean-teal patches 15-40 px out and amber around the close star
    float t = clamp(Fs + 0.45 * tail + 0.6 * q.y, 0.0, 1.0);
    vec3 col = t < 0.3 ? mix(MAROON, ROSE, t / 0.3)
             : t < 0.62 ? mix(ROSE, VIOLET, (t - 0.3) / 0.32)
             : mix(VIOLET, BLUE, (t - 0.62) / 0.38);
    float wA = 0.8 * min(1.0, 1.25 * fc) * smoothstep(0.04, 0.4, Fs);
    float wT = 0.72 * smoothstep(0.06, 0.2, Fs) * (1.0 - smoothstep(0.42, 0.78, Fs))
             * smoothstep(0.35, 0.65, n1 + 0.4 * q2.x) * (1.0 - wA);
    col = mix(col, TEAL, wT);
    col = mix(col, CLOSEGAS, wA);
    // sparse gold knots
    col = mix(col, GOLD, 0.7 * smoothstep(0.78, 0.95, n2) * smoothstep(0.6, 0.85, n1) * (1.0 - Fs));

    // ---- escaped stars: a few small ones where the clusters' light is strong
    vec2 s = leftHalf ? p : vec2(p.x - w, p.y);
    vec2 cell = floor(s / 5.0);
    float hs = hash(cell + (leftHalf ? seed : seed + 0.5) * 97.0);
    vec2 sp = (cell + 0.2 + 0.6 * vec2(hash(cell + 13.1), hash(cell + 71.7))) * 5.0;
    float star = 0.0;
    if (hs < 0.55 * pow(Fs, 1.4) * env * (lit ? 1.0 : 0.5)) {
        float b = hash(cell + 5.3);
        star = (0.25 + 0.75 * b * b * b) * exp(-dot(s - sp, s - sp) / (0.5 + 0.8 * b));
        star *= step(6.0, abs(p.x - mid)); // none where the two patterns meet
    }

    // ---- dust: dark lanes where the gas is thin, densest near the groups
    float Dd = (0.6 * Fs + 0.25 * Hs + tail) * env;
    float lane = (1.0 - smoothstep(0.3, 0.62, n1)) * (0.55 + 0.9 * n3);
    float a = dust * clamp(0.42 * Dd * lane, 0.0, 0.3);

    vec3 emit;
    if (lit) {
        vec3 sc = fc > 0.45 ? SALMON : YOUNG;
        emit = (col * I + sc * star * 0.9) * glow;
    } else {
        // Unlit: smoky maroon dust at about a third of the lit emission
        vec3 smoke = vec3(0.365, 0.157, 0.173) + Fs * vec3(0.376, 0.314, 0.086);
        emit = (smoke * I * 0.45 + OLD * star * 0.5) * glow;
        a *= 0.7;
    }
    // Light may be brighter than its alpha here: the wallpaper draws into an
    // opaque scene, so the gas simply adds to the galaxies behind it.
    fragColor = vec4(emit + DUSTC * a, a) * qt_Opacity;
}
