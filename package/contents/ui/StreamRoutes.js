// SPDX-License-Identifier: MIT
.pragma library

function seams(windows, panelTop) {
    const result = [];
    for (let i = 0; i < windows.length; ++i) {
        for (let j = i + 1; j < windows.length; ++j) {
            const a = windows[i].x <= windows[j].x ? windows[i] : windows[j];
            const b = a === windows[i] ? windows[j] : windows[i];
            const gap = b.x - a.x - a.width;
            const top = Math.max(0, a.y, b.y);
            const bottom = Math.min(panelTop, a.y + a.height, b.y + b.height);
            if (gap >= 4 && gap <= 24 && bottom - top >= 20) {
                result.push({x: b.x - gap / 2, top, bottom, left: a, right: b});
            }
        }
    }
    return result.sort((a, b) => a.x - b.x).slice(0, 32);
}

function column(star, panel, active, lanes, routed) {
    if (!active || !star || !panel)
        return [];
    const x = star.x + star.w / 2;
    const bottom = panel.y;
    const corner = x < active.x + active.width / 2 ? active.x : active.x + active.width;
    const top = Math.max(0, Math.min(bottom, active.y));
    if (bottom <= top)
        return [];
    if (!routed)
        return [[x, bottom], [corner, top]];
    let best = null;
    for (const lane of lanes) {
        if (lane.left !== active && lane.right !== active)
            continue;
        if (!best || Math.abs(lane.x - x) < Math.abs(best.x - x))
            best = lane;
    }
    if (best)
        return [[x, bottom], [x, bottom - 6], [best.x, bottom - 6], [best.x, top], [corner, top]];
    // Floating windows have open sky on the outside of the nearest corner.
    const outside = corner + (corner === active.x ? -8 : 8);
    return [[x, bottom], [outside, bottom - 8], [outside, top], [corner, top]];
}

function arcs(points, width, count, start, end) {
    const result = [];
    for (let i = 1; i < points.length; ++i) {
        const [x, y] = points[i - 1];
        const [X, Y] = points[i];
        const n = Math.max(1, Math.min(count, Math.ceil(Math.hypot(X - x, Y - y) * 1.4)));
        if (x !== X || y !== Y)
            result.push({type: "arc", x, y, X, Y, b: 0, w: width, k: start, l: end, n});
    }
    return result;
}
