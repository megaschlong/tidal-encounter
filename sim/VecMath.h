// SPDX-License-Identifier: MIT
#pragma once
#include "SimEngine.h"
#include <algorithm>
#include <cmath>

// Small vector helpers and the simulation's unit system, shared by the engine sources.
namespace {
constexpr float kPi  = 3.14159265358979323846f;
constexpr float kTau = 6.28318530717958647692f;
constexpr float kG   = 0.032f;

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return a * s; }
inline Vec3& operator+=(Vec3& a, Vec3 b) { a.x += b.x; a.y += b.y; a.z += b.z; return a; }
inline Vec3& operator-=(Vec3& a, Vec3 b) { a.x -= b.x; a.y -= b.y; a.z -= b.z; return a; }

inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float lenSq(Vec3 a) { return dot(a, a); }
inline float len(Vec3 a) { return std::sqrt(lenSq(a)); }
inline Vec3 normalize(Vec3 a) {
    float l = len(a);
    return l > 1e-7f ? a * (1.f / l) : Vec3{0.f, 1.f, 0.f};
}
inline Vec3 rotateAround(Vec3 v, Vec3 axis, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.f - c));
}
inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline Vec3 mix3(Vec3 a, Vec3 b, float t) { return a + (b - a) * clampf(t, 0.f, 1.f); }
} // namespace
