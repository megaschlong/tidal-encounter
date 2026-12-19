// SPDX-License-Identifier: MIT
// Same world-space field for the point renderer and the polar fallback.
// One primary and three faint candidates per cell. Even at double the
// background density, their probabilities stay below 0.25 and 0.59.
bool skyStar(vec2 id, float cells, float slot, float density, float amount, float soft,
             out vec2 position, out vec3 colour) {
    // Seed by layer and candidate as well as cell, never screen or frame.
    // Independent offsets cover the entire cell, leaving no grid of empty lanes.
    vec4 p = fract(vec4(id, cells, slot) * vec4(.1031, .1030, .0973, .1099));
    p += dot(p, p.wzxy + 33.33);
    vec4 rnd = fract((p.xxyz + p.yzzw) * p.zywx);
    bool faint = slot > .5;
    float probability = amount * density * (faint ? 8. * soft / 3. : 1.);
    if (rnd.z >= probability) return false;
    position = id + rnd.xy;
    // Density only changes admission, so stars already present stay put
    // with the same colour and brightness when more stars are requested.
    float rank = rnd.w * (faint ? soft : 1.);
    float r2 = rank * rank;
    float light = mix(.55, 9., r2 * r2 * r2 * rank);
    float tint = fract((p.x + p.z) * p.w);
    colour = mix(vec3(.44, .62, 1.), vec3(1., .77, .51), tint) * light;
    return true;
}
