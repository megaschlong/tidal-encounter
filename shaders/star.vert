#version 440
// SPDX-License-Identifier: MIT
//
// GPU vertex-pull one-pixel stars.
// Expands solo stars, soft-bringing star particles (with up to 196 soft
// stars each), and GrainCloud gas stars (clumped + 8 soft stars each) directly in
// the vertex shader from a static 4-byte index VBO and a tiny packed RGBA8 data
// texture (~0.75-1.25 MB). Eliminates multi-million-vertex CPU generation and
// streaming VBO churn in RAM and VRAM.
layout(location=0) in float vertId;
layout(location=0) out vec4 vColor;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float texInvW;      // 1.0 / texW (texW = 1024.0)
    float texInvH;      // 1.0 / texH
    float texW;         // 1024.0
    vec4 screen;        // xy = (W, H), zw = (1/devX, 1/devY)
    // Vertex-ID partitions:
    //   [0, soloEnd):             solo stars (1 vert each, 4 texels/star at soloTexBase)
    //   [soloEnd, softEnd):       soft-bringing stars (starStride verts each, 4 texels/star at softTexBase)
    //   [softEnd, totalVerts):    grain cloud chunks (36 verts/chunk = 4 primary x 9, chunk at chunkTexBase)
    vec4 counts;        // x = soloEnd, y = softEnd, z = totalVerts, w = starStride
    vec4 texBases;      // x = soloTexBase, y = softTexBase, z = cloudTexBase, w = chunkTexBase
    vec4 softParams;    // x = softCount (faint stars per parent), y = cloudPad (>= 4096.0),
                        // z = bright lift (share of the ceiling), w = gas stars' bright cut (246/256 by default)
};
layout(binding=1) uniform sampler2D dataTex;

const float TAU = 6.28318530718;
const float ONE_MINUS_EM3 = 0.95021293163; // 1 - exp(-3)
const float GRAIN_INV_RANGE = 0.95833333333; // 1 - 1/24
const float SOFT_LIN = 0.401;
const float SOFT_FLOOR = 4e-4;
const float SOFT_FADE = 0.3;
const float CLUMP_SHARE = 0.9;
const float CLUMP_SPREAD = 0.13;
const float SOFT_CLUMP = 0.33;

vec4 fetchTexel(float idx) {
    float row = floor(idx * texInvW);
    float col = idx - row * texW;
    return textureLod(dataTex, vec2((col + 0.5) * texInvW, (row + 0.5) * texInvH), 0.0);
}

float unpackU16(float lo, float hi) {
    return (lo * 255.0 + hi * 65280.0) / 65535.0;
}

float unpackLight(float lo, float hi) {
    float u = unpackU16(lo, hi);
    float u2 = u * u;
    return u2 / max(1.0 - u2, 1e-6);
}

float shownLight(float light, float c) {
    float cc = max(c, 1e-3);
    float x = light / cc;
    float x2 = x * x;
    return cc * x * inversesqrt(sqrt(1.0 + x2 * x2));
}

float softWeight(float shown) {
    if (shown <= 0.25 * SOFT_FLOOR) return 0.0;
    return smoothstep(0.25 * SOFT_FLOOR, SOFT_FLOOR, shown)
         * (1.0 - smoothstep((1.0 - SOFT_FADE) * SOFT_LIN, SOFT_LIN, shown));
}

// Sine-free 4-channel hash (works identically across GLSL 100 es / 120 / 150 / HLSL / MSL).
vec4 hash43(vec3 p) {
    vec4 p4 = fract(vec4(p.xyzx) * vec4(0.1031, 0.1030, 0.0973, 0.1099));
    p4 += dot(p4, p4.wzxy + 33.33);
    return fract((p4.xxyz + p4.yzzw) * p4.zywx);
}

float hash13(vec3 p) {
    vec3 p3 = fract(p * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return fract((p3.x + p3.y) * p3.z);
}

float discRadius(float u) {
    return sqrt(-log(max(1.0 - u * ONE_MINUS_EM3, 1e-6)) / 3.0);
}

void emitClip() {
    vColor = vec4(0.0);
    gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
    gl_PointSize = 1.0;
}

void emitStar(vec2 pos, vec3 rgb, float ceiling, float light) {
    if (light <= 0.0 || pos.x < -1.0 || pos.x > screen.x + 1.0 || pos.y < -1.0 || pos.y > screen.y + 1.0) {
        emitClip();
        return;
    }
    float lin = shownLight(light, ceiling);
    vColor = vec4(rgb * (pow(max(lin, 0.0), 1.0 / 2.2) * qt_Opacity), 0.0);
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
    gl_PointSize = 1.0;
}

void main() {
    if (vertId >= counts.z) {
        emitClip();
        return;
    }

    if (vertId < counts.y) {
        // ---- Star particle (solo or soft-bringing) -------------------------
        float starIdx;
        float sub;
        float base;
        if (vertId < counts.x) {
            starIdx = vertId;
            sub = 0.0;
            base = texBases.x + starIdx * 4.0;
        } else {
            float local = vertId - counts.x;
            starIdx = floor((local + 0.5) / counts.w);
            sub = local - starIdx * counts.w;
            base = texBases.y + starIdx * 4.0;
        }

        vec4 t0 = fetchTexel(base);
        vec4 t1 = fetchTexel(base + 1.0);
        vec4 t2 = fetchTexel(base + 2.0);
        vec2 pos = vec2(
            unpackU16(t0.r, t0.g) * (screen.x + 1024.0) - 512.0,
            unpackU16(t0.b, t0.a) * (screen.y + 1024.0) - 512.0
        );
        float light = unpackLight(t2.r, t2.g);
        vec4 t3 = fetchTexel(base + 3.0);
        if (sub < 0.5) {
            // t3.b set: a lifted bright star's soft stars only (its primary is drawn solo)
            if (t3.b > 0.5) emitClip();
            else emitStar(pos, t1.rgb, t1.a, light);
            return;
        }
        // Soft star e = sub - 1 (0 .. softCount-1)
        float e = sub - 1.0;
        float w = t2.b;
        if (w <= 0.0 || e >= softParams.x) {
            emitClip();
            return;
        }
        float reach = 2.0 + t2.a * 255.0;
        vec4 rnd = hash43(vec3(t3.r * 255.0, t3.g * 255.0, e * 13.7 + 1.3));
        // The original eight avoid the primary. Scatter the additional stars
        // more widely, including the centre, so dense groups do not form rings.
        float rho = e < 8.0 ? 2.0 + (reach - 2.0) * discRadius(rnd.x)
                            : 2.5 * reach * discRadius(rnd.x);
        float ang = TAU * rnd.y;
        float l = w * light * (0.7 + 0.3 * rnd.z);
        // A few bright points among many dim ones keep dense discs from
        // turning white. Leave the default group and its light intact.
        if (e >= 8.0) {
            float r2 = rnd.w * rnd.w;
            l *= mix(0.06, 1.0, r2 * r2 * r2);
        }
        if (e + 1.0 > softParams.x) l *= (softParams.x - e);
        pos += vec2(rho * cos(ang) * screen.z, rho * sin(ang) * screen.w);
        emitStar(pos, t1.rgb, t1.a, l);
        return;
    }

    // ---- GrainCloud gas stars (4 primary stars x 9 slots = 36 verts/chunk) -
    float local = vertId - counts.y;
    float chunkIdx = floor((local + 0.5) / 36.0);
    float rem = local - chunkIdx * 36.0;
    float jOff = floor(rem / 9.0);
    float sub = rem - jOff * 9.0; // 0 = primary, 1..8 = soft

    vec4 ch = fetchTexel(texBases.w + chunkIdx);
    float cloudIdx = floor(ch.r * 255.0 + ch.g * 65280.0 + 0.5);
    float jStart = floor(ch.b * 255.0 + ch.a * 65280.0 + 0.5);
    float j = jStart + jOff;

    float cBase = texBases.z + cloudIdx * 6.0;
    vec4 t4 = fetchTexel(cBase + 4.0);
    vec4 t5 = fetchTexel(cBase + 5.0);
    float n = (t4.r * 255.0 + t4.g * 65280.0) * (t5.a > 0.5 ? 0.125 : 1.0);
    float m = ceil(n);
    if (j >= m) {
        emitClip();
        return;
    }

    vec4 t3 = fetchTexel(cBase + 3.0);
    float seedLo = t5.g * 255.0;
    float seedHi = t5.b * 255.0;

    // Primary star j's brightness rank and ceiling (shared by its soft stars).
    float q = hash13(vec3(seedLo + 19.1, seedHi + 7.3, j * 1.13 + 0.5));
    float baseLight = unpackLight(t4.b, t4.a);
    float light = baseLight / max(1.0 - q * GRAIN_INV_RANGE, 1e-4);
    if (j + 1.0 >= m) light *= clamp(n - j, 0.0, 1.0);
    // The top-ranked share is bright (near-white ceiling); ranks picked beyond the
    // default top 10/256 are also lifted to a bright share of that ceiling.
    bool picked = q >= softParams.w;
    float ceiling = picked ? t5.r : t3.a;
    bool lift = picked && q < 246.0 / 256.0;

    float spread = CLUMP_SPREAD;
    vec4 rnd;
    if (sub < 0.5) {
        rnd = hash43(vec3(seedLo, seedHi, j + 1.0));
        if (lift) light = max(light, softParams.z * ceiling);
    } else {
        float w = softWeight(shownLight(light, ceiling));
        if (w <= 0.0) {
            emitClip();
            return;
        }
        rnd = hash43(vec3(seedLo + sub * 37.0, seedHi + sub * 13.0, j + 1.0));
        light *= w * (0.7 + 0.3 * rnd.w);
        spread = SOFT_CLUMP;
    }

    vec4 t0 = fetchTexel(cBase);
    vec4 t1 = fetchTexel(cBase + 1.0);
    vec4 t2 = fetchTexel(cBase + 2.0);
    float pad = softParams.y;
    vec2 center = vec2(
        unpackU16(t0.r, t0.g) * (screen.x + 2.0 * pad) - pad,
        unpackU16(t0.b, t0.a) * (screen.y + 2.0 * pad) - pad
    );
    vec2 axisA = vec2(unpackU16(t1.r, t1.g) * (2.0 * pad) - pad, unpackU16(t1.b, t1.a) * (2.0 * pad) - pad);
    vec2 axisB = vec2(unpackU16(t2.r, t2.g) * (2.0 * pad) - pad, unpackU16(t2.b, t2.a) * (2.0 * pad) - pad);

    float rho = discRadius(rnd.x);
    float ang = TAU * rnd.y;
    vec2 ePos = vec2(0.0);
    if (rnd.z < CLUMP_SHARE) {
        rho *= spread;
        float clumpIdx = floor(rnd.z * (3.0 / CLUMP_SHARE));
        vec4 cl = hash43(vec3(seedLo + 5.0, seedHi + 11.0, 7000.0 + clumpIdx * 23.0));
        float cr = 0.7 * discRadius(cl.x);
        float ca = TAU * cl.y;
        ePos = vec2(cr * cos(ca), cr * sin(ca));
    }
    ePos += vec2(rho * cos(ang), rho * sin(ang));
    vec2 pos = center + ePos.x * axisA + ePos.y * axisB;
    emitStar(pos, t3.rgb, ceiling, light);
}
