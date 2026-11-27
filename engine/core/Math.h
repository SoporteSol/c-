#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eng {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

inline float Clamp(float v, float lo, float hi) {
    return std::max(lo, std::min(v, hi));
}

inline int ClampInt(int v, int lo, int hi) {
    return std::max(lo, std::min(v, hi));
}

inline float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float Smoothstep(float edge0, float edge1, float x) {
    float denom = edge1 - edge0;
    if (fabsf(denom) < 1e-6f) return 0.0f;
    float t = Clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float WrapAngle(float a) {
    while (a > kPi)  a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline float DegToRad(float deg) {
    return deg * (kPi / 180.0f);
}

inline float RadToDeg(float rad) {
    return rad * (180.0f / kPi);
}

struct Vec2 {
    float x = 0.0f, y = 0.0f;
    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}
    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
};

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const { float inv = 1.0f / s; return {x * inv, y * inv, z * inv}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    Vec3& operator/=(float s) { float inv = 1.0f / s; x *= inv; y *= inv; z *= inv; return *this; }
};

inline Vec3 operator*(float s, const Vec3& v) { return {v.x * s, v.y * s, v.z * s}; }

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
    Vec4() = default;
    Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}
};

inline float Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

inline float LengthSq(const Vec3& v) {
    return Dot(v, v);
}

inline float Length(const Vec3& v) {
    return sqrtf(LengthSq(v));
}

inline Vec3 Normalize(const Vec3& v) {
    float lsq = LengthSq(v);
    if (lsq < 1e-10f) return {0.0f, 0.0f, 0.0f};
    float inv = 1.0f / sqrtf(lsq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

inline Vec3 RotateY(const Vec3& p, float yaw) {
    if (yaw == 0.0f) return p;
    float cy = cosf(yaw), sy = sinf(yaw);
    return {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
}

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    static Quat FromAxisAngle(const Vec3& axis, float angleRad) {
        float lsq = axis.x * axis.x + axis.y * axis.y + axis.z * axis.z;
        if (lsq < 1e-10f) return {0.0f, 0.0f, 0.0f, 1.0f};
        float inv = 1.0f / sqrtf(lsq);
        float half = angleRad * 0.5f;
        float s = sinf(half);
        return Normalize({axis.x * inv * s, axis.y * inv * s, axis.z * inv * s, cosf(half)});
    }

    Quat operator*(const Quat& rhs) const {
        return {
            w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
            w * rhs.y - x * rhs.z + y * rhs.w + z * rhs.x,
            w * rhs.z + x * rhs.y - y * rhs.x + z * rhs.w,
            w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z
        };
    }

    static Quat Normalize(const Quat& q) {
        float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (l < 1e-8f) return {0.0f, 0.0f, 0.0f, 1.0f};
        float inv = 1.0f / l;
        return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
    }

    static Quat Slerp(const Quat& aIn, Quat b, float t) {
        Quat a = Normalize(aIn);
        b = Normalize(b);
        float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        if (d < 0.0f) {
            b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w;
            d = -d;
        }
        if (d > 0.9995f) {
            return Normalize({
                a.x + (b.x - a.x) * t,
                a.y + (b.y - a.y) * t,
                a.z + (b.z - a.z) * t,
                a.w + (b.w - a.w) * t
            });
        }
        float theta0 = acosf(Clamp(d, -1.0f, 1.0f));
        float theta = theta0 * t;
        float sinTheta = sinf(theta);
        float sinTheta0 = sinf(theta0);
        float s0 = cosf(theta) - d * sinTheta / sinTheta0;
        float s1 = sinTheta / sinTheta0;
        return Normalize({
            s0 * a.x + s1 * b.x,
            s0 * a.y + s1 * b.y,
            s0 * a.z + s1 * b.z,
            s0 * a.w + s1 * b.w
        });
    }
};

// Row-vector DirectX 11 LH matrix convention (p' = p * M, translation in row 3)
struct alignas(16) Mat4 {
    float m[4][4]{};

    static Mat4 Identity() {
        Mat4 r;
        r.m[0][0] = r.m[1][1] = r.m[2][2] = r.m[3][3] = 1.0f;
        return r;
    }

    static Mat4 Scaling(float sx, float sy, float sz) {
        Mat4 r;
        r.m[0][0] = sx; r.m[1][1] = sy; r.m[2][2] = sz; r.m[3][3] = 1.0f;
        return r;
    }

    static Mat4 Translation(float tx, float ty, float tz) {
        Mat4 r = Identity();
        r.m[3][0] = tx; r.m[3][1] = ty; r.m[3][2] = tz;
        return r;
    }

    static Mat4 Translation(const Vec3& t) {
        return Translation(t.x, t.y, t.z);
    }

    static Mat4 RotationX(float angle) {
        Mat4 r = Identity();
        float c = cosf(angle), s = sinf(angle);
        r.m[1][1] = c;  r.m[1][2] = s;
        r.m[2][1] = -s; r.m[2][2] = c;
        return r;
    }

    static Mat4 RotationY(float yaw) {
        Mat4 r = Identity();
        if (yaw == 0.0f) return r;
        float c = cosf(yaw), s = sinf(yaw);
        r.m[0][0] = c; r.m[0][2] = -s;
        r.m[2][0] = s; r.m[2][2] = c;
        return r;
    }

    static Mat4 RotationZ(float roll) {
        Mat4 r = Identity();
        float c = cosf(roll), s = sinf(roll);
        r.m[0][0] = c;  r.m[0][1] = s;
        r.m[1][0] = -s; r.m[1][1] = c;
        return r;
    }

    static Mat4 FromQuat(const Quat& qIn) {
        Quat q = Quat::Normalize(qIn);
        float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        Mat4 r = Identity();
        r.m[0][0] = 1.0f - 2.0f * (yy + zz);
        r.m[0][1] = 2.0f * (xy + wz);
        r.m[0][2] = 2.0f * (xz - wy);
        r.m[1][0] = 2.0f * (xy - wz);
        r.m[1][1] = 1.0f - 2.0f * (xx + zz);
        r.m[1][2] = 2.0f * (yz + wx);
        r.m[2][0] = 2.0f * (xz + wy);
        r.m[2][1] = 2.0f * (yz - wx);
        r.m[2][2] = 1.0f - 2.0f * (xx + yy);
        return r;
    }

    static Mat4 FromTRS(const Vec3& t, const Quat& r, const Vec3& s) {
        Mat4 res = FromQuat(r);
        for (int k = 0; k < 3; ++k) {
            res.m[0][k] *= s.x;
            res.m[1][k] *= s.y;
            res.m[2][k] *= s.z;
        }
        res.m[3][0] = t.x;
        res.m[3][1] = t.y;
        res.m[3][2] = t.z;
        return res;
    }

    static Mat4 LookToLH(const Vec3& eye, const Vec3& dir, const Vec3& up) {
        Vec3 zaxis = Normalize(dir);
        if (LengthSq(zaxis) < 1e-8f) zaxis = {0.0f, 0.0f, 1.0f};
        Vec3 xaxis = Normalize(Cross(up, zaxis));
        if (LengthSq(xaxis) < 1e-8f) xaxis = {1.0f, 0.0f, 0.0f};
        Vec3 yaxis = Cross(zaxis, xaxis);

        Mat4 r = Identity();
        r.m[0][0] = xaxis.x; r.m[1][0] = xaxis.y; r.m[2][0] = xaxis.z; r.m[3][0] = -Dot(xaxis, eye);
        r.m[0][1] = yaxis.x; r.m[1][1] = yaxis.y; r.m[2][1] = yaxis.z; r.m[3][1] = -Dot(yaxis, eye);
        r.m[0][2] = zaxis.x; r.m[1][2] = zaxis.y; r.m[2][2] = zaxis.z; r.m[3][2] = -Dot(zaxis, eye);
        return r;
    }

    static Mat4 LookAtLH(const Vec3& eye, const Vec3& target, const Vec3& up) {
        return LookToLH(eye, target - eye, up);
    }

    static Mat4 PerspectiveFovLH(float fovRad, float aspect, float zn, float zf) {
        Mat4 r;
        float yScale = 1.0f / tanf(fovRad * 0.5f);
        float xScale = yScale / aspect;
        r.m[0][0] = xScale;
        r.m[1][1] = yScale;
        r.m[2][2] = zf / (zf - zn);
        r.m[2][3] = 1.0f;
        r.m[3][2] = (-zn * zf) / (zf - zn);
        return r;
    }

    static Mat4 OrthographicOffCenterLH(float l, float r, float b, float t, float zn, float zf) {
        Mat4 res = Identity();
        res.m[0][0] = 2.0f / (r - l);
        res.m[1][1] = 2.0f / (t - b);
        res.m[2][2] = 1.0f / (zf - zn);
        res.m[3][0] = (l + r) / (l - r);
        res.m[3][1] = (t + b) / (b - t);
        res.m[3][2] = zn / (zn - zf);
        res.m[3][3] = 1.0f;
        return res;
    }

    Mat4 operator*(const Mat4& o) const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j] + m[i][3] * o.m[3][j];
        return r;
    }

    Mat4 Transpose() const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[j][i];
        return r;
    }

    Mat4 InverseAffine() const {
        float det = Determinant3x3();
        if (fabsf(det) < 1e-10f) return Identity();
        float invDet = 1.0f / det;
        Mat4 r = Identity();
        r.m[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * invDet;
        r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * invDet;
        r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * invDet;
        r.m[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * invDet;
        r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * invDet;
        r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * invDet;
        r.m[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * invDet;
        r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * invDet;
        r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * invDet;
        r.m[3][0] = -(m[3][0] * r.m[0][0] + m[3][1] * r.m[1][0] + m[3][2] * r.m[2][0]);
        r.m[3][1] = -(m[3][0] * r.m[0][1] + m[3][1] * r.m[1][1] + m[3][2] * r.m[2][1]);
        r.m[3][2] = -(m[3][0] * r.m[0][2] + m[3][1] * r.m[1][2] + m[3][2] * r.m[2][2]);
        return r;
    }

    Mat4 Inverse() const {
        const float* a = &m[0][0];
        float inv[16]{};

        inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
                 a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
        inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
                  a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
        inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
                 a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
        inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
                   a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];

        inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
                  a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
        inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
                 a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
        inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
                  a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
        inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
                  a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];

        inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
                 a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
        inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
                  a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
        inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
                  a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
        inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
                   a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];

        inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
                  a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
        inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
                 a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
        inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
                   a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
        inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
                  a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

        float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
        if (fabsf(det) < 1e-12f) return Identity();
        float invDet = 1.0f / det;
        Mat4 res;
        float* r = &res.m[0][0];
        for (int i = 0; i < 16; ++i) r[i] = inv[i] * invDet;
        return res;
    }

    Vec4 TransformPoint(const Vec3& p) const {
        return {
            p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0],
            p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
            p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2],
            p.x * m[0][3] + p.y * m[1][3] + p.z * m[2][3] + m[3][3]
        };
    }

    Vec3 TransformPoint3(const Vec3& p) const {
        return {
            p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0],
            p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
            p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2]
        };
    }

    Vec3 TransformNormal(const Vec3& n) const {
        return Normalize({
            n.x * m[0][0] + n.y * m[1][0] + n.z * m[2][0],
            n.x * m[0][1] + n.y * m[1][1] + n.z * m[2][1],
            n.x * m[0][2] + n.y * m[1][2] + n.z * m[2][2]
        });
    }

    float Determinant3x3() const {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
             - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
             + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    }
};

struct Frustum {
    Vec4 planes[6]{};

    static Frustum Extract(const Mat4& vp) {
        Frustum f;
        // Row-vector convention: clip_j = pos * col_j(vp)
        auto col = [&](int j) -> Vec4 {
            return {vp.m[0][j], vp.m[1][j], vp.m[2][j], vp.m[3][j]};
        };
        Vec4 c0 = col(0), c1 = col(1), c2 = col(2), c3 = col(3);
        f.planes[0] = {c3.x + c0.x, c3.y + c0.y, c3.z + c0.z, c3.w + c0.w}; // Left
        f.planes[1] = {c3.x - c0.x, c3.y - c0.y, c3.z - c0.z, c3.w - c0.w}; // Right
        f.planes[2] = {c3.x + c1.x, c3.y + c1.y, c3.z + c1.z, c3.w + c1.w}; // Bottom
        f.planes[3] = {c3.x - c1.x, c3.y - c1.y, c3.z - c1.z, c3.w - c1.w}; // Top
        f.planes[4] = {c2.x,        c2.y,        c2.z,        c2.w       }; // Near [0..1]
        f.planes[5] = {c3.x - c2.x, c3.y - c2.y, c3.z - c2.z, c3.w - c2.w}; // Far

        for (auto& p : f.planes) {
            float l = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
            if (l > 1e-8f) {
                float inv = 1.0f / l;
                p.x *= inv; p.y *= inv; p.z *= inv; p.w *= inv;
            }
        }
        return f;
    }

    bool IntersectsSphere(const Vec3& center, float radius) const {
        for (const auto& p : planes) {
            float dist = p.x * center.x + p.y * center.y + p.z * center.z + p.w;
            if (dist < -radius) return false;
        }
        return true;
    }
};

} // namespace eng
