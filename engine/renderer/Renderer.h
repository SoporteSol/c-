#pragma once

#include "engine/core/GraphicsConfig.h"
#include "engine/core/Math.h"
#include "engine/renderer/GltfAsset.h"
#include "engine/renderer/RenderDevice.h"
#include "engine/renderer/ShaderLibrary.h"
#include "engine/renderer/ShadowSystem.h"
#include "engine/renderer/TextureFactory.h"
#include "engine/renderer/VertexTypes.h"

#include <array>
#include <vector>

namespace eng {

struct CameraFrame {
    Vec3  eye      = {0.0f, 3.0f, -8.0f};
    Vec3  fwd      = {0.0f, 0.0f, 1.0f};
    float fovRad   = 1.15f;
    float nearZ    = 0.25f;
    float farZ     = 1400.0f;
};

struct RenderStats {
    UINT drawCalls      = 0;
    UINT shadowDraws    = 0;
    UINT triangles      = 0;
    UINT culledDraws    = 0;
};

class Renderer {
public:
    bool Init(HWND hwnd, int width, int height, GraphicsConfig& cfg);
    void Shutdown();

    void OnResize(int windowW, int windowH, const GraphicsConfig& cfg);
    bool ReloadShaders();

    void BeginFrame(const CameraFrame& cam, const GraphicsConfig& cfg, float totalTimeSec);
    void SubmitSubMesh(
        const MeshBuffer& mesh,
        UINT indexStart,
        UINT indexCount,
        const PbrMaterial& mat,
        const Mat4& world,
        const Vec3& boundsCenter,
        float boundsRadius,
        bool castShadow = true);
    void SubmitGltf(
        const GltfAsset& asset,
        const Mat4& world,
        const Vec3& paintColor,
        const Vec3& boundsCenter,
        float boundsRadius,
        bool castShadow = true);
    void SubmitGltfWheel(
        const GltfAsset& asset,
        int wheelIdx,
        const Mat4& world,
        const Vec3& boundsCenter,
        float boundsRadius,
        bool castShadow = true);
    void SubmitSkinnedGltf(
        const GltfAsset& asset,
        const Mat4& world,
        const Mat4 bones[96],
        const Vec3& boundsCenter,
        float boundsRadius,
        bool castShadow = true);
    void SubmitWater(const MeshBuffer& mesh, const Mat4& world);
    void SetDynamicLights(
        const Vec3& headPos,
        const Vec3& headDir,
        float headIntensity,
        const Vec3& policePos,
        float policeIntensity);

    void RenderWorld(const GraphicsConfig& cfg);
    void Present(const GraphicsConfig& cfg);

    RenderDevice&       Device() { return m_dev; }
    TextureFactory&     Textures() { return m_texFactory; }
    const RenderStats&  Stats() const { return m_stats; }
    Vec3                CurrentSunDir() const { return m_sunDir; }

private:
    struct DrawItem {
        const MeshBuffer* mesh = nullptr;
        UINT              indexStart = 0;
        UINT              indexCount = 0;
        PbrMaterial       mat;
        Mat4              world = Mat4::Identity();
        Vec3              center = {0.0f, 0.0f, 0.0f};
        float             radius = 1.0f;
        bool              castShadow = true;
        int               bonesIdx = -1;
    };

    void UpdateAtmosphere(const GraphicsConfig& cfg);
    void UploadObjectCB(const Mat4& world, const PbrMaterial& mat);
    void DrawPassShadow(const GraphicsConfig& cfg);
    void DrawPassMain(const GraphicsConfig& cfg);
    void DrawPassSky();
    void DrawPassWater();
    void DrawPassSSAO(const GraphicsConfig& cfg);
    void DrawPassBloom(const GraphicsConfig& cfg);
    void DrawPassComposite();

    RenderDevice   m_dev;
    ShaderLibrary  m_shaders;
    TextureFactory m_texFactory;
    ShadowSystem   m_shadows;

    ID3D11Buffer*  m_frameCB   = nullptr;
    ID3D11Buffer*  m_objectCB  = nullptr;
    ID3D11Buffer*  m_bonesCB   = nullptr;
    ID3D11Buffer*  m_shadowCB  = nullptr;

    CameraFrame    m_cam;
    Mat4           m_view = Mat4::Identity();
    Mat4           m_proj = Mat4::Identity();
    Mat4           m_viewProj = Mat4::Identity();
    Frustum        m_camFrustum;

    Vec3           m_sunDir     = {0.5f, 0.4f, 0.6f};
    Vec3           m_sunColor   = {1.0f, 0.9f, 0.75f};
    Vec3           m_skyZenith  = {0.18f, 0.36f, 0.68f};
    Vec3           m_skyHorizon = {0.72f, 0.56f, 0.42f};
    float          m_nightFactor = 0.0f;
    float          m_exposure    = 1.05f;
    float          m_fogDensity  = 0.0011f;
    float          m_totalTime   = 0.0f;

    Vec3           m_headlightPos       = {0.0f, 0.0f, 0.0f};
    Vec3           m_headlightDir       = {0.0f, 0.0f, 1.0f};
    float          m_headlightIntensity = 0.0f;
    Vec3           m_policeLightPos     = {0.0f, 0.0f, 0.0f};
    float          m_policeLightIntensity = 0.0f;

    std::vector<DrawItem>              m_drawQueue;
    std::vector<std::array<Mat4, 96>>  m_bonePalettes;
    const MeshBuffer*                  m_waterMesh = nullptr;
    Mat4                               m_waterWorld = Mat4::Identity();

    RenderStats                        m_stats;
    LONGLONG                           m_qpcFreq = 0;
    LONGLONG                           m_lastPresentQpc = 0;
};

} // namespace eng
