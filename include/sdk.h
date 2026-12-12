#pragma once

#include <cmath>
#include <cstdint>

struct Vector {
    float x, y, z;
    Vector operator+(const Vector& o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vector operator-(const Vector& o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vector operator*(float s) const { return { x * s, y * s, z * s }; }
};

struct QAngle {
    float pitch, yaw, roll;
};

constexpr float RAD2DEG = 57.29577951308232f;
constexpr float DEG2RAD = 0.017453292519943295f;

inline float Dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline float Length(const Vector& v) { return std::sqrt(Dot(v, v)); }

inline Vector Normalize(const Vector& v) {
    const float l = Length(v);
    if (l <= 0.0001f) return { 0.0f, 0.0f, 0.0f };
    return { v.x / l, v.y / l, v.z / l };
}

inline QAngle CalcAngle(const Vector& src, const Vector& dst) {
    Vector d = dst - src;
    float hyp = std::sqrt(d.x * d.x + d.y * d.y);
    QAngle a{};
    a.pitch = std::atan2f(-d.z, hyp) * RAD2DEG;
    a.yaw   = std::atan2f(d.y, d.x) * RAD2DEG;
    a.roll  = 0.0f;
    return a;
}

inline float NormalizeAngle(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

inline float AngleDelta(const QAngle& a, const QAngle& b) {
    float dp = NormalizeAngle(a.pitch - b.pitch);
    float dy = NormalizeAngle(a.yaw - b.yaw);
    return std::sqrt(dp * dp + dy * dy);
}

inline bool IsFinite(float f) { return std::isfinite(f); }

inline bool IsFinite(const Vector& v) { return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z); }

inline bool WorldToScreen(const float* m, const Vector& p, float w, float h,
                          float& outX, float& outY) {
    const float clipW = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
    if (!IsFinite(clipW) || clipW < 0.001f) return false;

    const float inv = 1.0f / clipW;
    const float cx = (m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3]) * inv;
    const float cy = (m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7]) * inv;

    outX = (cx * 0.5f + 0.5f) * w;
    outY = (0.5f - cy * 0.5f) * h;
    return IsFinite(outX) && IsFinite(outY);
}
