#include "engine/renderer/ShadowSystem.h"
#include "engine/core/Log.h"

#include <algorithm>
#include <cmath>

namespace eng {

bool ShadowSystem::Init(ID3D11Device* dev, int resolution) {
    return CreateResources(dev, resolution);
}

void ShadowSystem::EnsureResolution(ID3D11Device* dev, int resolution) {
    if (resolution != m_resolution && resolution > 0) {
        CreateResources(dev, resolution);
    }
}

void ShadowSystem::Shutdown() {
    if (m_srv) { m_srv->Release(); m_srv = nullptr; }
    for (int i = 0; i < kMaxCascades; ++i) {
        if (m_dsv[i]) { m_dsv[i]->Release(); m_dsv[i] = nullptr; }
    }
    if (m_tex) { m_tex->Release(); m_tex = nullptr; }
    m_resolution = 0;
}

bool ShadowSystem::CreateResources(ID3D11Device* dev, int resolution) {
    Shutdown();
    m_resolution = ClampInt(resolution, 256, 4096);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(m_resolution);
    td.Height = static_cast<UINT>(m_resolution);
    td.MipLevels = 1;
    td.ArraySize = kMaxCascades;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, &m_tex)) || !m_tex) {
        Log::Error("Failed to create CSM Texture2DArray (%dx%d)", m_resolution, m_resolution);
        return false;
    }

    for (int i = 0; i < kMaxCascades; ++i) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
        dsvd.Format = DXGI_FORMAT_D32_FLOAT;
        dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dsvd.Texture2DArray.MipSlice = 0;
        dsvd.Texture2DArray.FirstArraySlice = static_cast<UINT>(i);
        dsvd.Texture2DArray.ArraySize = 1;
        if (FAILED(dev->CreateDepthStencilView(m_tex, &dsvd, &m_dsv[i]))) {
            Shutdown();
            return false;
        }
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    srvd.Texture2DArray.MostDetailedMip = 0;
    srvd.Texture2DArray.MipLevels = 1;
    srvd.Texture2DArray.FirstArraySlice = 0;
    srvd.Texture2DArray.ArraySize = kMaxCascades;
    if (FAILED(dev->CreateShaderResourceView(m_tex, &srvd, &m_srv))) {
        Shutdown();
        return false;
    }

    Log::Info("CSM Shadow Array created: %dx%dx%d", m_resolution, m_resolution, kMaxCascades);
    return true;
}

void ShadowSystem::ComputeCascades(
    const Vec3& camPos,
    const Vec3& camFwd,
    float fovRad,
    float aspect,
    float nearZ,
    const Vec3& sunDir,
    int cascadeCount,
    float drawDist)
{
    m_splits[0] = 28.0f;
    m_splits[1] = 95.0f;
    m_splits[2] = std::min(280.0f, drawDist * 0.45f);

    Vec3 lightDir = Normalize(sunDir);
    if (lightDir.y < 0.10f) {
        lightDir = Normalize({lightDir.x, 0.10f, lightDir.z});
    }
    Vec3 up = (fabsf(lightDir.y) > 0.96f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    Mat4 camView = Mat4::LookToLH(camPos, camFwd, {0.0f, 1.0f, 0.0f});

    for (int c = 0; c < kMaxCascades; ++c) {
        if (c >= cascadeCount) {
            m_cascadeVP[c] = Mat4::Identity();
            continue;
        }
        float zn = (c == 0) ? nearZ : m_splits[c - 1];
        float zf = m_splits[c];
        Mat4 sliceProj = Mat4::PerspectiveFovLH(fovRad, aspect, zn, zf);
        Mat4 invSlice = (camView * sliceProj).Inverse();

        Vec3 corners[8];
        Vec3 center{0.0f, 0.0f, 0.0f};
        int idx = 0;
        for (int z = 0; z < 2; ++z) {
            float ndcZ = (z == 0) ? 0.0f : 1.0f;
            for (int y = 0; y < 2; ++y) {
                float ndcY = (y == 0) ? -1.0f : 1.0f;
                for (int x = 0; x < 2; ++x) {
                    float ndcX = (x == 0) ? -1.0f : 1.0f;
                    Vec4 w = invSlice.TransformPoint({ndcX, ndcY, ndcZ});
                    float invW = (fabsf(w.w) > 1e-6f) ? (1.0f / w.w) : 1.0f;
                    corners[idx] = {w.x * invW, w.y * invW, w.z * invW};
                    center += corners[idx];
                    ++idx;
                }
            }
        }
        center *= (1.0f / 8.0f);

        float radius = 0.0f;
        for (const auto& pt : corners) {
            radius = std::max(radius, Length(pt - center));
        }
        radius = ceilf(radius * 4.0f) * 0.25f;

        Vec3 eye = center + lightDir * (radius + 140.0f);
        Mat4 lightView = Mat4::LookAtLH(eye, center, up);

        // Snap ortho center to shadow texel grid to prevent shadow swimming
        float texelSize = (2.0f * radius) / static_cast<float>(std::max(m_resolution, 256));
        Vec3 centerLS = lightView.TransformPoint3(center);
        centerLS.x = floorf(centerLS.x / texelSize) * texelSize;
        centerLS.y = floorf(centerLS.y / texelSize) * texelSize;

        Mat4 lightProj = Mat4::OrthographicOffCenterLH(
            centerLS.x - radius, centerLS.x + radius,
            centerLS.y - radius, centerLS.y + radius,
            1.0f, radius * 2.0f + 280.0f
        );
        m_cascadeVP[c] = lightView * lightProj;
    }
}

} // namespace eng
