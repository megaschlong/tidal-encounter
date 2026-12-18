#version 440
// SPDX-License-Identifier: MIT
//
// GPU vertex-pull background sky stars: draws the exact 4-layer spherical star
// field of sky.frag as 1-pixel GL_POINTS from a static index buffer, avoiding
// evaluating 4x4 cell hashes on all 8.3M screen pixels per frame.
layout(location=0) in float vertId;
layout(location=0) out vec4 vColor;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float brightness;
    float focal;
    float sceneScale;
    vec4 resAndPort;    // xy = resolution, z = portrait (0/1), w = totalVerts
    vec4 canvas;        // full picture in item pixels (x, y, w, h)
    mat4 camBasis;      // columns: screen right, screen down, back (toward eye)
    // Per layer (4 layers):
    //   grid[i]  = (ixStart, iyStart, nx, vertOffset)
    //   meta[i]  = (cells, shift, amount, soft)
    //   extra[i] = (gain, ixWrapMin, vertEnd, starCount)
    vec4 layerGrid[4];
    vec4 layerMeta[4];
    vec4 layerExtra[4];
};
layout(binding=1) uniform sampler2D hazeTex;

const float PI  = 3.14159265359;
const float TAU = 6.28318530718;

float hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx)*.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y)*p3.z);
}
float rankLight(float rank) {
    float r2 = rank * rank;
    float r4 = r2 * r2;
    return mix(.55, 9., r4 * r2 * rank);
}
vec3 starColour(vec2 id) { return mix(vec3(.44, .62, 1.), vec3(1., .77, .51), hash(id)); }

void main() {
    if (vertId >= resAndPort.w) {
        vColor = vec4(0.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        gl_PointSize = 1.0;
        return;
    }

    vec4 g, m, ex;
    if (vertId < layerExtra[0].z) {
        g = layerGrid[0]; m = layerMeta[0]; ex = layerExtra[0];
    } else if (vertId < layerExtra[1].z) {
        g = layerGrid[1]; m = layerMeta[1]; ex = layerExtra[1];
    } else if (vertId < layerExtra[2].z) {
        g = layerGrid[2]; m = layerMeta[2]; ex = layerExtra[2];
    } else {
        g = layerGrid[3]; m = layerMeta[3]; ex = layerExtra[3];
    }

    // Star count (0.25-2): scales the chance of a primary and of a soft extra per
    // cell; above 1 each cell gets a second extra slot.
    float count = ex.w;
    float slots = count > 1.0 ? 3.0 : 2.0;
    float local = vertId - g.w;
    float cellIdx = floor(local / slots);
    float slot = local - cellIdx * slots; // 0 = primary, 1..2 = soft extras
    float iyOff = floor(cellIdx / g.z);
    float ixOff = cellIdx - iyOff * g.z;

    float cells = m.x;
    float ixRaw = g.x + ixOff;
    // Wrap longitude cell index into the exact [ixWrapMin, ixWrapMin + cells - 1]
    // range that sky.frag's atan() produces, so +-180 deg seams match identically.
    float ix = ex.y + mod(ixRaw - ex.y, cells);
    float iy = g.y + iyOff;
    vec2 id = vec2(ix, iy);

    float amount = min(m.z * count, 1.0);
    float soft = m.w;
    vec2 offset;
    vec3 starCol;
    if (slot < 0.5) {
        float h = hash(id + 12.3);
        if (h < 1.0 - amount) {
            vColor = vec4(0.0);
            gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
            gl_PointSize = 1.0;
            return;
        }
        offset = vec2(hash(id + 6.0), hash(id + 19.0)) * 0.68 - 0.34;
        starCol = starColour(id + 30.0) * rankLight((h - (1.0 - amount)) / amount) * ex.x;
    } else {
        float extra = 8.0 * m.z * soft * count / (slots - 1.0);
        float e2 = slot - 1.0;
        float h2 = hash(id + 47.1 + 24.2 * e2);
        if (h2 >= extra) {
            vColor = vec4(0.0);
            gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
            gl_PointSize = 1.0;
            return;
        }
        offset = vec2(hash(id + 53.0 + 30.0 * e2), hash(id + 61.0 + 30.0 * e2)) * 0.68 - 0.34;
        starCol = starColour(id + 67.0 + 30.0 * e2) * rankLight(min(h2 / extra, 1.0) * soft) * ex.x;
    }

    vec2 skyTurns = (id + 0.5 + offset) / cells - m.y;
    float lon = skyTurns.x * TAU;
    float lat = skyTurns.y * TAU;
    if (abs(lat) >= 0.499 * PI) {
        vColor = vec4(0.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        gl_PointSize = 1.0;
        return;
    }

    float cLat = cos(lat);
    vec3 dir = vec3(sin(lon) * cLat, sin(lat), cos(lon) * cLat);
    float cz = -dot(dir, camBasis[2].xyz);
    if (cz <= 0.05) {
        vColor = vec4(0.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        gl_PointSize = 1.0;
        return;
    }
    vec2 view = vec2(dot(dir, camBasis[0].xyz), dot(dir, camBasis[1].xyz)) * (focal / cz);
    vec2 p = resAndPort.z > 0.5 ? vec2(-view.y, view.x) : view;
    vec2 pos = p * sceneScale + canvas.xy + 0.5 * canvas.zw;
    if (pos.x < -1.0 || pos.x > resAndPort.x + 1.0 || pos.y < -1.0 || pos.y > resAndPort.y + 1.0) {
        vColor = vec4(0.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        gl_PointSize = 1.0;
        return;
    }

    // Exact additive delta over the baked haze background: tonemap(bg + star) - tonemap(bg).
    float haze = textureLod(hazeTex, vec2(skyTurns.x + 0.5, lat / PI + 0.5), 0.0).r;
    vec3 bg = vec3(0.004, 0.006, 0.014) + vec3(0.018, 0.020, 0.038) * (haze * haze);
    float k = brightness * 1.55;
    vec3 c0 = pow(1.0 - exp(-bg * k), vec3(0.89));
    vec3 c1 = pow(1.0 - exp(-(bg + starCol) * k), vec3(0.89));
    vColor = vec4(max(c1 - c0, vec3(0.0)) * qt_Opacity, 0.0);
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
    gl_PointSize = 1.0;
}
