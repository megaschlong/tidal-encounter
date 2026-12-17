#version 440
// SPDX-License-Identifier: MIT
//
// Background sky (baked 3D haze + far galaxies). Background stars are drawn as
// GPU vertex-pull 1-pixel points in skystar.vert, except in the rare case where
// a focused portrait looks near a world pole (resAndFlags.w > 0.5), where the
// exact analytic fallback runs here.
layout(location=0) in vec2 vUV;
layout(location=0) out vec4 fragColor;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float brightness;
    float focal;
    float pad0;
    vec4 resAndFlags; // xy = resolution, z = portrait (0/1), w = drawStarsInFrag (0/1)
    vec4 canvas;      // full picture in item pixels (x, y, w, h)
    mat4 camBasis;    // columns: screen right, screen down, back (toward eye)
};
layout(binding=1) uniform sampler2D hazeTex;

const float PI  = 3.14159265359;
const float TAU = 6.28318530718;

float hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx)*.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y)*p3.z);
}
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f*f*(3. - 2.*f);
    return mix(
        mix(hash(i), hash(i + vec2(1., 0.)), f.x),
        mix(hash(i + vec2(0., 1.)), hash(i + 1.), f.x),
        f.y
    );
}
float fbm(vec2 p) {
    float v = 0., a = .5;
    for (int i = 0; i < 5; ++i) {
        v += a*noise(p);
        p = mat2(1.6, 1.2, -1.2, 1.6)*p + 17.3;
        a *= .5;
    }
    return v;
}
mat2 rot(float a) { float s = sin(a), c = cos(a); return mat2(c, -s, s, c); }

float sceneScale(vec2 size) {
    return min(max(size.x, size.y)/1.81, min(size.x, size.y));
}
vec2 scenePosition(vec2 uv) {
    vec2 p = (uv*resAndFlags.xy - canvas.xy - .5*canvas.zw)/sceneScale(canvas.zw);
    return resAndFlags.z > .5 ? vec2(p.y, -p.x) : p;
}

float rankLight(float rank) {
    float r2 = rank * rank;
    float r4 = r2 * r2;
    return mix(.55, 9., r4 * r2 * rank);
}
vec3 starColour(vec2 id) { return mix(vec3(.44, .62, 1.), vec3(1., .77, .51), hash(id)); }

vec3 starsFallback(vec2 sky, float cells, float amount, float soft, mat2 toPix, vec2 halfPix) {
    vec2 p = sky*cells;
    vec2 id0 = floor(p);
    vec2 toward = sign(fract(p) - .5);
    float extra = 8.*amount*soft;
    vec2 reach = vec2(.34) + halfPix*cells + 1e-3;
    mat2 toPixCell = toPix / cells;
    vec3 sum = vec3(0.);
    for (int i = 0; i < 4; ++i) {
        vec2 id = id0 + toward*vec2(float(i - (i/2)*2), float(i/2));
        if (any(greaterThan(abs(id + .5 - p), reach))) continue;
        float h = hash(id + 12.3);
        if (h >= 1. - amount) {
            vec2 offset = vec2(hash(id + 6.), hash(id + 19.))*.68 - .34;
            vec2 d = toPixCell*(id + .5 + offset - p);
            if (abs(d.x) < .5 && abs(d.y) < .5)
                sum += starColour(id + 30.)*rankLight((h - (1. - amount))/amount);
        }
        float h2 = hash(id + 47.1);
        if (h2 < extra) {
            vec2 offset = vec2(hash(id + 53.), hash(id + 61.))*.68 - .34;
            vec2 d = toPixCell*(id + .5 + offset - p);
            if (abs(d.x) < .5 && abs(d.y) < .5)
                sum += starColour(id + 67.)*rankLight(h2/extra*soft);
        }
    }
    return sum;
}

vec3 farGalaxies(vec3 dir, float lon, float lat) {
    const float cellsPerTurn = 24.;
    vec2 g = vec2(lon, lat)*(cellsPerTurn/TAU);
    vec2 id = floor(g);
    float h = hash(id + 71.7);
    if (h > .86) return vec3(0.);

    vec2 jitter = vec2(hash(id + 3.1), hash(id + 9.7)) - .5;
    vec2 cCell = id + .5 + jitter*.46;
    // Early reject in cell space before trig/projection (max angular radius = 0.031*1.3 = 0.0403 rad = 0.154 cells).
    vec2 dg = abs(g - cCell);
    float cosLat = max(sqrt(max(1. - dir.y*dir.y, 0.)), 0.08);
    if (dg.y > 0.165 || dg.x * cosLat > 0.165) return vec3(0.);

    vec2 c = cCell*(TAU/cellsPerTurn);
    vec3 gd = vec3(sin(c.x)*cos(c.y), sin(c.y), cos(c.x)*cos(c.y));
    vec3 e1 = normalize(vec3(gd.z, 0., -gd.x));
    vec3 e2 = cross(gd, e1);
    vec2 q = vec2(dot(dir, e1), dot(dir, e2))/max(dot(dir, gd), .2);

    float size = mix(.010, .031, pow(hash(id + 15.2), 1.6));
    float seed = hash(id + 27.9)*40.;
    vec2 p = rot(hash(id + 33.3)*TAU)*q/size;
    p.y /= mix(.24, .92, hash(id + 41.1));
    float r = length(p);
    if (r > 1.3) return vec3(0.);

    float kind = hash(id + 52.6);
    float warmth = hash(id + 60.4);
    float gain = mix(.42, .74, hash(id + 66.6));
    vec3 core = mix(vec3(.91, .72, .50), vec3(.96, .86, .74), warmth);
    vec3 col;
    if (kind > .76) {
        col = core*(exp(-r*4.2)*.55 + exp(-r*r*40.)*.5);
    } else {
        float hand = kind > .38 ? 1. : -1.;
        float wind = mix(4.6, 7.2, hash(id + 78.3));
        float a = atan(p.y, p.x)*hand;
        float arms = pow(.5 + .5*cos(2.*a - wind*log(r + .13) + seed), 4.);
        float detail = fbm(p*25. + seed);
        vec3 disc = mix(vec3(.30, .43, .68), vec3(.52, .46, .58), warmth*warmth);
        col = disc*(.12 + arms)*exp(-r*3.)*(.35 + detail);
        col += core*exp(-r*r*58.)*.7;
    }
    return col*gain*(1. - smoothstep(.75, 1.3, r));
}

void main() {
    vec2 view = scenePosition(vUV);
    vec3 dir = normalize(camBasis[0].xyz*view.x + camBasis[1].xyz*view.y - camBasis[2].xyz*focal);
    float lon = atan(dir.x, dir.z);
    float lat = asin(clamp(dir.y, -1., 1.));
    vec2 skyTurns = vec2(lon, lat)/TAU;

    float haze = texture(hazeTex, vec2(skyTurns.x + .5, lat/PI + .5)).r;
    vec3 sky = vec3(.004, .006, .014) + vec3(.018, .020, .038)*(haze*haze);
    sky += farGalaxies(dir, lon, lat);

    if (resAndFlags.w > .5) {
        vec2 sx = dFdx(skyTurns), sy = dFdy(skyTurns);
        sx.x -= floor(sx.x + .5);
        sy.x -= floor(sy.x + .5);
        float det = sx.x*sy.y - sx.y*sy.x;
        vec2 halfPix = .5*(abs(sx) + abs(sy));
        mat2 toPix = abs(det) > 1e-14 ? mat2(sy.y, -sx.y, -sx.x, sx.x)/det : mat2(0.);
        sky += starsFallback(skyTurns + .419, 6320., .12, .92, toPix, halfPix)*.12;
        sky += starsFallback(skyTurns, 3160., .10, .77, toPix, halfPix)*.34;
        sky += starsFallback(skyTurns + .137, 1264., .09, .67, toPix, halfPix)*.60;
        sky += starsFallback(skyTurns + .291, 550., .075, .68, toPix, halfPix)*.56;
    }

    fragColor = vec4(pow(1. - exp(-sky*brightness*1.55), vec3(.89)), 1.)*qt_Opacity;
}
