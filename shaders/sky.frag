#version 440
// SPDX-License-Identifier: MIT
//
// The sky is a function of world-space view direction, so it pans correctly as
// the camera circles the barycentre: stars and far galaxies sit at infinity and
// only the camera's orientation moves them.
layout(location=0) in vec2 qt_TexCoord0;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 resolution;
    float brightness;
    float focal;     // eye-to-image-plane distance in scene units
    mat4 camBasis;   // columns: screen right, screen down, back (toward the eye)
    vec4 canvas;     // full picture in item pixels (x, y, w, h); spans screens when enabled
};

const float TAU = 6.28318530718;

float hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx)*.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y)*p3.z);
}
float hash3(vec3 p) {
    p = fract(p*.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y)*p.z);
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
// 3D value noise: seamless over the whole sphere of directions
float noise3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f*f*(3. - 2.*f);
    return mix(
        mix(mix(hash3(i), hash3(i + vec3(1., 0., 0.)), f.x),
            mix(hash3(i + vec3(0., 1., 0.)), hash3(i + vec3(1., 1., 0.)), f.x), f.y),
        mix(mix(hash3(i + vec3(0., 0., 1.)), hash3(i + vec3(1., 0., 1.)), f.x),
            mix(hash3(i + vec3(0., 1., 1.)), hash3(i + 1.), f.x), f.y),
        f.z
    );
}
float fbm3(vec3 p) {
    float v = 0., a = .5;
    for (int i = 0; i < 4; ++i) {
        v += a*noise3(p);
        p = p.yzx*2.03 + 17.3;
        a *= .5;
    }
    return v;
}
mat2 rot(float a) { float s = sin(a), c = cos(a); return mat2(c, -s, s, c); }

float sceneScale(vec2 size) {
    return min(max(size.x, size.y)/1.81, min(size.x, size.y));
}
// Pixel of this item -> scene units, measured from the centre of the canvas
vec2 scenePosition(vec2 uv) {
    vec2 p = (uv*resolution - canvas.xy - .5*canvas.zw)/sceneScale(canvas.zw);
    return canvas.z < canvas.w ? vec2(p.y, -p.x) : p;
}

// One star per populated cell of a longitude/latitude grid. `sky` is in turns,
// `cells` is cells per turn (even, so the grid closes on itself at +-180 deg),
// `px` is the size of a screen pixel in turns.
vec3 stars(vec2 sky, float cosLat, float cells, float amount, float px) {
    vec2 p = sky*cells;
    vec2 id = floor(p), f = fract(p) - .5;
    float h = hash(id + 12.3);
    if (h < 1. - amount) return vec3(0.);
    vec2 offset = vec2(hash(id + 6.), hash(id + 19.))*.68 - .34;
    // Undo the longitude squeeze so stars stay round away from the equator
    float d = length((f - offset)*vec2(cosLat, 1.));
    float radius = mix(.012, .045, pow(h, 12.));
    // Never let a star shrink below a pixel-sized Gaussian: its light then moves
    // smoothly across the pixel grid as the sky pans instead of twinkling.
    float soft = max(radius, .8*px*cells);
    float point = exp(-d*d/(soft*soft));
    float halo = exp(-d*d/(radius*radius*9.))*.12;
    vec3 col = mix(vec3(.44, .62, 1.), vec3(1., .77, .51), hash(id + 30.));
    return col*(point + halo)*(.25 + pow(h, 8.)*.9);
}

// Far galaxies: one per populated 15-degree cell, each a small spiral or
// elliptical with its own size, tilt, inclination, winding and colour.
vec3 farGalaxies(vec3 dir, float lon, float lat) {
    const float cellsPerTurn = 24.;
    vec2 g = vec2(lon, lat)*(cellsPerTurn/TAU);
    vec2 id = floor(g);
    float h = hash(id + 71.7);
    if (h > .86) return vec3(0.);

    vec2 jitter = vec2(hash(id + 3.1), hash(id + 9.7)) - .5;
    vec2 c = (id + .5 + jitter*.46)*(TAU/cellsPerTurn);
    vec3 gd = vec3(sin(c.x)*cos(c.y), sin(c.y), cos(c.x)*cos(c.y));
    vec3 e1 = normalize(vec3(gd.z, 0., -gd.x));
    vec3 e2 = cross(gd, e1);
    vec2 q = vec2(dot(dir, e1), dot(dir, e2))/max(dot(dir, gd), .2);

    float size = mix(.010, .031, pow(hash(id + 15.2), 1.6));   // radians at r = 1
    float seed = hash(id + 27.9)*40.;
    vec2 p = rot(hash(id + 33.3)*TAU)*q/size;
    p.y /= mix(.24, .92, hash(id + 41.1));                      // inclination
    float r = length(p);
    if (r > 1.3) return vec3(0.);

    float kind = hash(id + 52.6);
    float warmth = hash(id + 60.4);
    float gain = mix(.42, .74, hash(id + 66.6));
    vec3 core = mix(vec3(.91, .72, .50), vec3(.96, .86, .74), warmth);
    vec3 col;
    if (kind > .76) {
        // Elliptical: smooth warm glow, no arms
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
    vec2 view = scenePosition(qt_TexCoord0);
    vec3 dir = normalize(camBasis[0].xyz*view.x + camBasis[1].xyz*view.y - camBasis[2].xyz*focal);

    float lon = atan(dir.x, dir.z);
    float lat = asin(clamp(dir.y, -1., 1.));
    float cosLat = max(sqrt(1. - dir.y*dir.y), .05);
    vec2 skyTurns = vec2(lon, lat)/TAU;
    float px = 1./(sceneScale(canvas.zw)*focal*TAU);

    float haze = fbm3(dir*9.7 + 42.);
    vec3 sky = vec3(.004, .006, .014) + vec3(.018, .020, .038)*pow(haze, 2.);
    sky += stars(skyTurns, cosLat, 3160., .10, px)*.34;
    sky += stars(skyTurns + .137, cosLat, 1264., .09, px)*.60;
    sky += farGalaxies(dir, lon, lat);
    sky += stars(skyTurns + .291, cosLat, 550., .075, px)*.56;
    fragColor = vec4(pow(1. - exp(-sky*brightness*1.55), vec3(.89)), 1.)*qt_Opacity;
}
