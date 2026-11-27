#pragma once

#include <d3d11.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// ============================================================
// Matemáticas 3D portables + Estructuras glTF 2.0
// ============================================================
struct Vec2 {
    float x = 0.0f, y = 0.0f;
};

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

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
        float theta0 = acosf(std::clamp(d, -1.0f, 1.0f));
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

inline Vec3 Normalize(const Vec3& v) {
    float lenSq = Dot(v, v);
    if (lenSq < 1e-8f) return {0.0f, 0.0f, 0.0f};
    float inv = 1.0f / sqrtf(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline float WrapAngle(float a) {
    while (a > 3.14159265f)  a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

inline Vec3 RotateY(const Vec3& p, float yaw) {
    if (yaw == 0.0f) return p;
    float cy = cosf(yaw), sy = sinf(yaw);
    return { p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy };
}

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

    static Mat4 RotationY(float yaw) {
        Mat4 r = Identity();
        if (yaw == 0.0f) return r;
        float c = cosf(yaw), s = sinf(yaw);
        r.m[0][0] = c; r.m[0][2] = -s;
        r.m[2][0] = s; r.m[2][2] = c;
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
        Vec3 xaxis = Normalize(Cross(up, zaxis));
        Vec3 yaxis = Cross(zaxis, xaxis);

        Mat4 r = Identity();
        r.m[0][0] = xaxis.x; r.m[1][0] = xaxis.y; r.m[2][0] = xaxis.z; r.m[3][0] = -Dot(xaxis, eye);
        r.m[0][1] = yaxis.x; r.m[1][1] = yaxis.y; r.m[2][1] = yaxis.z; r.m[3][1] = -Dot(yaxis, eye);
        r.m[0][2] = zaxis.x; r.m[1][2] = zaxis.y; r.m[2][2] = zaxis.z; r.m[3][2] = -Dot(zaxis, eye);
        return r;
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

// Vértice unificado para ciudad, terreno, agua y modelos .glb (con soporte skinning GPU)
struct ModelVertex {
    Vec3     pos;
    Vec3     normal;
    Vec4     color;
    Vec2     uv;
    float    matId;
    uint32_t joints[4]{};
    float    weights[4]{};
};

struct GltfSubMesh {
    UINT indexStart    = 0;
    UINT indexCount    = 0;
    int  texIndex      = -1;
    bool paintable     = false;
    bool doubleSided   = false;
    Vec3 emissiveColor = {0.0f, 0.0f, 0.0f};
};

struct GltfSkelNode {
    int  parent    = -1;
    bool hasMatrix = false;
    Mat4 matrix    = Mat4::Identity();
    Vec3 t         = {0.0f, 0.0f, 0.0f};
    Quat r         = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 s         = {1.0f, 1.0f, 1.0f};
};

struct GltfAnimChannel {
    int nodeIdx = -1;
    int path    = 0; // 0 = translation, 1 = rotation, 2 = scale
    std::vector<float> times;
    std::vector<float> values;
};

struct GltfAnimClip {
    std::string name;
    float duration = 0.0f;
    std::vector<GltfAnimChannel> channels;
};

struct GltfModel {
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    std::vector<ID3D11ShaderResourceView*> textures;
    std::vector<GltfSubMesh> submeshes;

    bool hasSkin = false;
    Mat4 modelToLH = Mat4::Identity();
    std::vector<GltfSkelNode> nodes;
    std::vector<int> jointNodes;
    std::vector<Mat4> invBindMatrices;
    std::vector<GltfAnimClip> clips;

    Vec3 boundsSize = {0.0f, 0.0f, 0.0f};
    UINT triCount   = 0;
    bool loaded     = false;
};

struct GltfLoadOptions {
    float targetSize         = 0.0f; // > 0 normaliza la dimensión elegida a targetSize metros
    int   sizeAxis           = 1;    // 0 = factor directo, 1 = altura Y, 2 = máx X/Z horizontal
    float baseYawOffset      = 0.0f; // rotación en Y (DX11 LH) para orientar el frente a +Z
    bool  isVehicle          = false;
    bool  isBuilding         = false;
    bool  isStreetLamp       = false;
    bool  isTrafficLight     = false;
    bool  paintableBody      = true; // permite pintar carrocería en autos
    bool  bakeStaticRestSkin = false;
    std::vector<std::string> skipNodeSubstrings;
    std::vector<std::string> skipMatSubstrings;
};

bool LoadGltfModel(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::string& path, const GltfLoadOptions& opts, GltfModel& out);
int  FindGltfClip(const GltfModel& m, const char* nameSubstr);
void EvaluateGltfSkin(const GltfModel& m, int clipIdx, float timeSec, Mat4 outBones[96]);
void ReleaseGltfModel(GltfModel& m);
