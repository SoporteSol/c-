#pragma once

#include "engine/core/Math.h"

#include <d3d11.h>

namespace eng {

class ShadowSystem {
public:
    static constexpr int kMaxCascades = 3;

    bool Init(ID3D11Device* dev, int resolution);
    void EnsureResolution(ID3D11Device* dev, int resolution);
    void Shutdown();

    void ComputeCascades(
        const Vec3& camPos,
        const Vec3& camFwd,
        float fovRad,
        float aspect,
        float nearZ,
        const Vec3& sunDir,
        int cascadeCount,
        float drawDist);

    int Resolution() const { return m_resolution; }
    ID3D11DepthStencilView*   CascadeDSV(int idx) const { return (idx >= 0 && idx < kMaxCascades) ? m_dsv[idx] : nullptr; }
    ID3D11ShaderResourceView* SRV() const { return m_srv; }
    const Mat4&               CascadeVP(int idx) const { return m_cascadeVP[idx]; }
    const float*              SplitDepths() const { return m_splits; }

private:
    bool CreateResources(ID3D11Device* dev, int resolution);

    int                       m_resolution = 0;
    ID3D11Texture2D*          m_tex = nullptr;
    ID3D11DepthStencilView*   m_dsv[kMaxCascades]{};
    ID3D11ShaderResourceView* m_srv = nullptr;
    Mat4                      m_cascadeVP[kMaxCascades]{};
    float                     m_splits[kMaxCascades]{26.0f, 92.0f, 260.0f};
};

} // namespace eng
