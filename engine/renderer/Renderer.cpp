#include "engine/renderer/Renderer.h"
#include "engine/core/Log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace eng {

namespace {

struct alignas(16) FrameCBData {
    Mat4  view;
    Mat4  proj;
    Mat4  viewProj;
    Mat4  invViewProj;
    Mat4  invProj;
    Mat4  cascadeVP[3];
    Vec4  camPos;
    Vec4  sunDir;
    Vec4  sunColor;
    Vec4  skyZenith;
    Vec4  skyHorizon;
    Vec4  cascadeSplits;
    Vec4  screenParams;
    Vec4  fogParams;
    uint32_t renderFlags[4];
    Vec4  headlightPos;
    Vec4  headlightDir;
    Vec4  policeLightPos;
};

struct alignas(16) ObjectCBData {
    Mat4     world;
    Mat4     worldInvTrans;
    Vec4     baseColorTint;
    Vec4     emissiveTint;
    Vec4     pbrParams;
    uint32_t matFlags[4];
};

struct alignas(16) BonesCBData {
    Mat4 bones[96];
};

struct alignas(16) ShadowCascadeCBData {
    Mat4 shadowVP;
};

ID3D11Buffer* CreateDynamicCB(ID3D11Device* dev, UINT byteWidth) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (byteWidth + 15u) & ~15u;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Buffer* buf = nullptr;
    dev->CreateBuffer(&bd, nullptr, &buf);
    return buf;
}

template <typename T>
void UpdateCB(ID3D11DeviceContext* ctx, ID3D11Buffer* buf, const T& data) {
    if (!buf) return;
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(ctx->Map(buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        memcpy(ms.pData, &data, sizeof(T));
        ctx->Unmap(buf, 0);
    }
}

void SetViewport(ID3D11DeviceContext* ctx, int w, int h) {
    D3D11_VIEWPORT vp{};
    vp.Width = static_cast<float>(std::max(1, w));
    vp.Height = static_cast<float>(std::max(1, h));
    vp.MaxDepth = 1.0f;
    ctx->RSSetViewports(1, &vp);
}

} // namespace

bool Renderer::Init(HWND hwnd, int width, int height, GraphicsConfig& cfg) {
    if (!m_dev.Init(hwnd, width, height, cfg)) return false;

    if (!m_shaders.Init(m_dev.Dev())) {
        Log::Error("ShaderLibrary initialization failed");
        return false;
    }
    if (!m_texFactory.Init(m_dev.Dev(), m_dev.Ctx())) {
        Log::Error("TextureFactory initialization failed");
        return false;
    }
    if (!m_shadows.Init(m_dev.Dev(), cfg.shadowMapRes)) {
        Log::Error("ShadowSystem initialization failed");
        return false;
    }

    m_frameCB  = CreateDynamicCB(m_dev.Dev(), sizeof(FrameCBData));
    m_objectCB = CreateDynamicCB(m_dev.Dev(), sizeof(ObjectCBData));
    m_bonesCB  = CreateDynamicCB(m_dev.Dev(), sizeof(BonesCBData));
    m_shadowCB = CreateDynamicCB(m_dev.Dev(), sizeof(ShadowCascadeCBData));

    LARGE_INTEGER li{};
    QueryPerformanceFrequency(&li);
    m_qpcFreq = li.QuadPart;
    QueryPerformanceCounter(&li);
    m_lastPresentQpc = li.QuadPart;

    m_drawQueue.reserve(512);
    m_bonePalettes.reserve(64);
    Log::Info("Renderer initialized cleanly.");
    return (m_frameCB && m_objectCB && m_bonesCB && m_shadowCB);
}

void Renderer::Shutdown() {
    if (m_frameCB)  { m_frameCB->Release(); m_frameCB = nullptr; }
    if (m_objectCB) { m_objectCB->Release(); m_objectCB = nullptr; }
    if (m_bonesCB)  { m_bonesCB->Release(); m_bonesCB = nullptr; }
    if (m_shadowCB) { m_shadowCB->Release(); m_shadowCB = nullptr; }

    m_shadows.Shutdown();
    m_texFactory.Shutdown();
    m_shaders.Shutdown();
    m_dev.Shutdown();
}

void Renderer::OnResize(int windowW, int windowH, const GraphicsConfig& cfg) {
    m_dev.EnsureTargetsMatch(windowW, windowH, cfg);
}

bool Renderer::ReloadShaders() {
    return m_shaders.ReloadAll(m_dev.Dev());
}

void Renderer::SetDynamicLights(
    const Vec3& headPos,
    const Vec3& headDir,
    float headIntensity,
    const Vec3& policePos,
    float policeIntensity)
{
    m_headlightPos         = headPos;
    m_headlightDir         = (LengthSq(headDir) > 1e-6f) ? Normalize(headDir) : Vec3{0.0f, 0.0f, 1.0f};
    m_headlightIntensity   = Clamp(headIntensity, 0.0f, 1.0f);
    m_policeLightPos       = policePos;
    m_policeLightIntensity = Clamp(policeIntensity, 0.0f, 1.0f);
}

void Renderer::UpdateAtmosphere(const GraphicsConfig& cfg) {
    // 0..24 hour sun arc: sunrise ~6, noon ~12, golden hour ~17, night <6 or >19
    float hour = cfg.timeOfDay;
    float sunAngle = ((hour - 6.0f) / 12.0f) * kPi;
    float elev = sinf(sunAngle);
    float azim = (hour / 24.0f) * kTwoPi;

    float dayFactor = Clamp((elev + 0.12f) / 0.42f, 0.0f, 1.0f);
    m_nightFactor = 1.0f - dayFactor;

    Vec3 rawSun = {cosf(azim) * cosf(sunAngle), std::max(elev, 0.14f), sinf(azim) * cosf(sunAngle)};
    m_sunDir = Normalize(rawSun);

    float sunset = Smoothstep(0.02f, 0.36f, elev) * (1.0f - Smoothstep(0.36f, 0.72f, elev));
    Vec3 noonSun{1.0f, 0.96f, 0.90f};
    Vec3 goldSun{1.0f, 0.58f, 0.28f};
    Vec3 moonCol{0.28f, 0.38f, 0.62f};
    float sunIntensity = Lerp(0.68f, 3.85f, dayFactor) * Lerp(1.0f, 0.88f, sunset);
    m_sunColor = Lerp(moonCol, Lerp(noonSun, goldSun, sunset), dayFactor) * sunIntensity;

    Vec3 zenithDay{0.07f, 0.28f, 0.72f}, zenithGold{0.14f, 0.16f, 0.42f}, zenithNight{0.015f, 0.024f, 0.065f};
    Vec3 horizDay{0.58f, 0.78f, 0.96f},  horizGold{0.98f, 0.44f, 0.22f},  horizNight{0.045f, 0.055f, 0.11f};
    m_skyZenith  = Lerp(zenithNight, Lerp(zenithDay, zenithGold, sunset), dayFactor);
    m_skyHorizon = Lerp(horizNight,  Lerp(horizDay,  horizGold,  sunset), dayFactor);

    m_exposure = Lerp(1.48f, 1.05f, dayFactor);
    m_fogDensity = Lerp(0.00095f, 0.00055f, dayFactor);
}

void Renderer::BeginFrame(const CameraFrame& cam, const GraphicsConfig& cfg, float totalTimeSec) {
    m_cam = cam;
    m_totalTime = totalTimeSec;
    m_drawQueue.clear();
    m_bonePalettes.clear();
    m_waterMesh = nullptr;
    m_stats = {};

    m_dev.EnsureTargetsMatch(m_dev.WindowWidth(), m_dev.WindowHeight(), cfg);
    m_shadows.EnsureResolution(m_dev.Dev(), cfg.shadowMapRes);

    UpdateAtmosphere(cfg);

    float aspect = static_cast<float>(std::max(1, m_dev.RenderWidth())) /
                   static_cast<float>(std::max(1, m_dev.RenderHeight()));
    m_view = Mat4::LookToLH(cam.eye, cam.fwd, {0.0f, 1.0f, 0.0f});
    m_proj = Mat4::PerspectiveFovLH(cam.fovRad, aspect, cam.nearZ, cam.farZ);
    m_viewProj = m_view * m_proj;
    m_camFrustum = Frustum::Extract(m_viewProj);

    m_shadows.ComputeCascades(
        cam.eye, cam.fwd, cam.fovRad, aspect, cam.nearZ,
        m_sunDir, cfg.shadowCascades, cfg.drawDistance
    );

    FrameCBData cb{};
    cb.view        = m_view.Transpose();
    cb.proj        = m_proj.Transpose();
    cb.viewProj    = m_viewProj.Transpose();
    cb.invViewProj = m_viewProj.Inverse().Transpose();
    cb.invProj     = m_proj.Inverse().Transpose();
    for (int i = 0; i < 3; ++i) cb.cascadeVP[i] = m_shadows.CascadeVP(i).Transpose();
    cb.camPos      = {cam.eye, totalTimeSec};
    cb.sunDir      = {m_sunDir, cfg.roadWetness};
    cb.sunColor    = {m_sunColor, m_exposure};
    cb.skyZenith   = {m_skyZenith, m_nightFactor};
    cb.skyHorizon  = {m_skyHorizon, m_fogDensity};
    const float* splits = m_shadows.SplitDepths();
    cb.cascadeSplits = {splits[0], splits[1], splits[2], 1.0f / static_cast<float>(std::max(m_shadows.Resolution(), 256))};
    float rw = static_cast<float>(std::max(1, m_dev.RenderWidth()));
    float rh = static_cast<float>(std::max(1, m_dev.RenderHeight()));
    cb.screenParams = {rw, rh, 1.0f / rw, 1.0f / rh};
    cb.fogParams    = {cfg.drawDistance, cfg.bloomIntensity, 0.0f, 1.0f};
    cb.renderFlags[0] = cfg.BuildFeatureFlags();
    cb.renderFlags[1] = static_cast<uint32_t>(cfg.shadowCascades);
    cb.renderFlags[2] = static_cast<uint32_t>(cfg.shadowPcfQuality);
    cb.renderFlags[3] = static_cast<uint32_t>(cfg.ssaoQuality);
    cb.headlightPos   = {m_headlightPos, m_headlightIntensity};
    cb.headlightDir   = {m_headlightDir, totalTimeSec};
    cb.policeLightPos = {m_policeLightPos, m_policeLightIntensity};

    UpdateCB(m_dev.Ctx(), m_frameCB, cb);
}

void Renderer::SubmitSubMesh(
    const MeshBuffer& mesh,
    UINT indexStart,
    UINT indexCount,
    const PbrMaterial& mat,
    const Mat4& world,
    const Vec3& boundsCenter,
    float boundsRadius,
    bool castShadow)
{
    if (!mesh.vb || !mesh.ib || indexCount == 0) return;
    DrawItem item;
    item.mesh = &mesh;
    item.indexStart = indexStart;
    item.indexCount = indexCount;
    item.mat = mat;
    item.world = world;
    item.center = boundsCenter;
    item.radius = boundsRadius;
    item.castShadow = castShadow;
    item.bonesIdx = -1;
    m_drawQueue.push_back(item);
}

void Renderer::SubmitGltf(
    const GltfAsset& asset,
    const Mat4& world,
    const Vec3& paintColor,
    const Vec3& boundsCenter,
    float boundsRadius,
    bool castShadow)
{
    if (!asset.loaded) return;
    for (const auto& sub : asset.submeshes) {
        PbrMaterial m = sub.material;
        if (m.paintable) {
            m.baseColor = {paintColor.x, paintColor.y, paintColor.z, 1.0f};
        }
        SubmitSubMesh(asset.chassis, sub.indexStart, sub.indexCount, m, world, boundsCenter, boundsRadius, castShadow);
    }
}

void Renderer::SubmitGltfWheel(
    const GltfAsset& asset,
    int wheelIdx,
    const Mat4& world,
    const Vec3& boundsCenter,
    float boundsRadius,
    bool castShadow)
{
    if (!asset.loaded || wheelIdx < 0 || wheelIdx >= 4 || !asset.wheels[wheelIdx].valid) return;
    const WheelMesh& wm = asset.wheels[wheelIdx];
    for (const auto& sub : wm.submeshes) {
        SubmitSubMesh(wm.mesh, sub.indexStart, sub.indexCount, sub.material, world, boundsCenter, boundsRadius, castShadow);
    }
}

void Renderer::SubmitSkinnedGltf(
    const GltfAsset& asset,
    const Mat4& world,
    const Mat4 bones[96],
    const Vec3& boundsCenter,
    float boundsRadius,
    bool castShadow)
{
    if (!asset.loaded) return;
    int paletteIdx = -1;
    if (asset.hasSkin && bones) {
        paletteIdx = static_cast<int>(m_bonePalettes.size());
        m_bonePalettes.emplace_back();
        memcpy(m_bonePalettes.back().data(), bones, sizeof(Mat4) * 96);
    }

    for (const auto& sub : asset.submeshes) {
        DrawItem item;
        item.mesh = &asset.chassis;
        item.indexStart = sub.indexStart;
        item.indexCount = sub.indexCount;
        item.mat = sub.material;
        item.world = world;
        item.center = boundsCenter;
        item.radius = boundsRadius;
        item.castShadow = castShadow;
        item.bonesIdx = paletteIdx;
        m_drawQueue.push_back(item);
    }
}

void Renderer::SubmitWater(const MeshBuffer& mesh, const Mat4& world) {
    m_waterMesh = &mesh;
    m_waterWorld = world;
}

void Renderer::UploadObjectCB(const Mat4& world, const PbrMaterial& mat) {
    ObjectCBData ob{};
    ob.world = world.Transpose();
    ob.worldInvTrans = world.InverseAffine().Transpose().Transpose(); // N' = N * (W^-1)^T uploaded transposed
    ob.baseColorTint = mat.baseColor;
    ob.emissiveTint  = {mat.emissiveColor, mat.emissiveBoost};
    ob.pbrParams     = {mat.metallic, mat.roughness, mat.clearcoat, mat.aoStrength};
    ob.matFlags[0]   = mat.flags;
    UpdateCB(m_dev.Ctx(), m_objectCB, ob);
}

void Renderer::RenderWorld(const GraphicsConfig& cfg) {
    ID3D11DeviceContext* ctx = m_dev.Ctx();
    ID3D11Buffer* cbs[4] = {m_frameCB, m_objectCB, m_bonesCB, m_shadowCB};
    ctx->VSSetConstantBuffers(0, 4, cbs);
    ctx->PSSetConstantBuffers(0, 4, cbs);

    ID3D11SamplerState* samps[4] = {
        m_dev.SampWrapAniso(),
        m_dev.SampLinearClamp(),
        m_dev.SampPointClamp(),
        m_dev.SampShadowCmp()
    };
    ctx->PSSetSamplers(0, 4, samps);

    // Unbind shadow SRV before writing depth slices
    ID3D11ShaderResourceView* nullSrvs[5]{};
    ctx->PSSetShaderResources(0, 5, nullSrvs);

    DrawPassShadow(cfg);
    DrawPassMain(cfg);
    DrawPassSky();
    DrawPassWater();
    DrawPassSSAO(cfg);
    DrawPassBloom(cfg);
    DrawPassComposite();
}

void Renderer::DrawPassShadow(const GraphicsConfig& cfg) {
    int count = ClampInt(cfg.shadowCascades, 0, ShadowSystem::kMaxCascades);
    if (count == 0) return;

    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();
    int res = m_shadows.Resolution();
    SetViewport(ctx, res, res);

    ctx->IASetInputLayout(sh.pbrLayout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(sh.shadowVS, nullptr, 0);
    ctx->PSSetShader(nullptr, nullptr, 0);
    ctx->RSSetState(m_dev.RsShadow());
    ctx->OMSetDepthStencilState(m_dev.DssDefault(), 0);
    ctx->OMSetBlendState(m_dev.BsOpaque(), nullptr, 0xffffffff);

    UINT stride = sizeof(PbrVertex), offset = 0;
    const MeshBuffer* lastMesh = nullptr;
    int lastBones = -2;

    for (int c = 0; c < count; ++c) {
        ID3D11DepthStencilView* dsv = m_shadows.CascadeDSV(c);
        if (!dsv) continue;
        ctx->OMSetRenderTargets(0, nullptr, dsv);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

        ShadowCascadeCBData scb{m_shadows.CascadeVP(c).Transpose()};
        UpdateCB(ctx, m_shadowCB, scb);
        Frustum cFrust = Frustum::Extract(m_shadows.CascadeVP(c));

        for (const auto& item : m_drawQueue) {
            if (!item.castShadow) continue;
            if (item.radius < 0.15f) continue;
            if (!cFrust.IntersectsSphere(item.center, item.radius)) continue;

            if (item.mesh != lastMesh) {
                lastMesh = item.mesh;
                ctx->IASetVertexBuffers(0, 1, &item.mesh->vb, &stride, &offset);
                ctx->IASetIndexBuffer(item.mesh->ib, DXGI_FORMAT_R32_UINT, 0);
            }
            if (item.bonesIdx >= 0 && item.bonesIdx != lastBones) {
                lastBones = item.bonesIdx;
                BonesCBData bcb{};
                for (int j = 0; j < 96; ++j) bcb.bones[j] = m_bonePalettes[item.bonesIdx][j].Transpose();
                UpdateCB(ctx, m_bonesCB, bcb);
            }
            UploadObjectCB(item.world, item.mat);
            ctx->DrawIndexed(item.indexCount, item.indexStart, 0);
            ++m_stats.shadowDraws;
        }
    }
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

void Renderer::DrawPassMain(const GraphicsConfig& cfg) {
    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();

    const float clearHdr[4]  = {0.0f, 0.0f, 0.0f, 1.0f};
    const float clearNorm[4] = {0.5f, 0.5f, 0.0f, 1.0f};
    ctx->ClearRenderTargetView(m_dev.HdrScene().rtv, clearHdr);
    ctx->ClearRenderTargetView(m_dev.ViewNormal().rtv, clearNorm);
    ctx->ClearDepthStencilView(m_dev.SceneDSV(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    ID3D11RenderTargetView* rtvs[2] = {m_dev.HdrScene().rtv, m_dev.ViewNormal().rtv};
    ctx->OMSetRenderTargets(2, rtvs, m_dev.SceneDSV());
    SetViewport(ctx, m_dev.RenderWidth(), m_dev.RenderHeight());

    ctx->IASetInputLayout(sh.pbrLayout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(sh.pbrVS, nullptr, 0);
    ctx->PSSetShader(sh.pbrPS, nullptr, 0);
    ctx->OMSetDepthStencilState(m_dev.DssDefault(), 0);
    ctx->OMSetBlendState(m_dev.BsOpaque(), nullptr, 0xffffffff);

    ID3D11ShaderResourceView* shadowSrv = m_shadows.SRV();
    ctx->PSSetShaderResources(4, 1, &shadowSrv);

    UINT stride = sizeof(PbrVertex), offset = 0;
    const MeshBuffer* lastMesh = nullptr;
    int lastBones = -2;
    bool lastDouble = false;
    ctx->RSSetState(m_dev.RsBack());

    float maxDist = cfg.drawDistance;

    for (const auto& item : m_drawQueue) {
        float dist = Length(item.center - m_cam.eye);
        if (dist - item.radius > maxDist || !m_camFrustum.IntersectsSphere(item.center, item.radius)) {
            ++m_stats.culledDraws;
            continue;
        }

        if (item.mat.doubleSided != lastDouble) {
            lastDouble = item.mat.doubleSided;
            ctx->RSSetState(lastDouble ? m_dev.RsNone() : m_dev.RsBack());
        }
        if (item.mesh != lastMesh) {
            lastMesh = item.mesh;
            ctx->IASetVertexBuffers(0, 1, &item.mesh->vb, &stride, &offset);
            ctx->IASetIndexBuffer(item.mesh->ib, DXGI_FORMAT_R32_UINT, 0);
        }
        if (item.bonesIdx >= 0 && item.bonesIdx != lastBones) {
            lastBones = item.bonesIdx;
            BonesCBData bcb{};
            for (int j = 0; j < 96; ++j) bcb.bones[j] = m_bonePalettes[item.bonesIdx][j].Transpose();
            UpdateCB(ctx, m_bonesCB, bcb);
        }

        UploadObjectCB(item.world, item.mat);
        ID3D11ShaderResourceView* texs[4] = {
            item.mat.albedo   ? item.mat.albedo   : m_texFactory.DefaultWhite(),
            item.mat.normal   ? item.mat.normal   : m_texFactory.DefaultNormal(),
            item.mat.orm      ? item.mat.orm      : m_texFactory.DefaultORM(),
            item.mat.emissive ? item.mat.emissive : m_texFactory.DefaultBlack()
        };
        ctx->PSSetShaderResources(0, 4, texs);

        ctx->DrawIndexed(item.indexCount, item.indexStart, 0);
        ++m_stats.drawCalls;
        m_stats.triangles += item.indexCount / 3;
    }
}

void Renderer::DrawPassSky() {
    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();

    ID3D11RenderTargetView* rtv = m_dev.HdrScene().rtv;
    ctx->OMSetRenderTargets(1, &rtv, m_dev.SceneDSV());
    ctx->IASetInputLayout(nullptr);
    ctx->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
    ctx->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
    ctx->VSSetShader(sh.skyVS, nullptr, 0);
    ctx->PSSetShader(sh.skyPS, nullptr, 0);
    ctx->RSSetState(m_dev.RsNone());
    ctx->OMSetDepthStencilState(m_dev.DssReadOnlyLessEqual(), 0);
    ctx->OMSetBlendState(m_dev.BsOpaque(), nullptr, 0xffffffff);
    ctx->Draw(3, 0);
    ++m_stats.drawCalls;
}

void Renderer::DrawPassWater() {
    if (!m_waterMesh || !m_waterMesh->vb || !m_waterMesh->ib) return;
    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();

    ID3D11RenderTargetView* rtvs[2] = {m_dev.HdrScene().rtv, m_dev.ViewNormal().rtv};
    ctx->OMSetRenderTargets(2, rtvs, m_dev.SceneDSV());

    PbrMaterial wmat;
    UploadObjectCB(m_waterWorld, wmat);

    ctx->IASetInputLayout(sh.pbrLayout);
    UINT stride = sizeof(PbrVertex), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &m_waterMesh->vb, &stride, &offset);
    ctx->IASetIndexBuffer(m_waterMesh->ib, DXGI_FORMAT_R32_UINT, 0);
    ctx->VSSetShader(sh.waterVS, nullptr, 0);
    ctx->PSSetShader(sh.waterPS, nullptr, 0);
    ctx->RSSetState(m_dev.RsNone());
    ctx->OMSetDepthStencilState(m_dev.DssDefault(), 0);
    ctx->DrawIndexed(m_waterMesh->indexCount, 0, 0);
    ++m_stats.drawCalls;
    m_stats.triangles += m_waterMesh->indexCount / 3;
}

void Renderer::DrawPassSSAO(const GraphicsConfig& cfg) {
    if (cfg.ssaoQuality <= 0) return;

    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();

    ctx->OMSetDepthStencilState(m_dev.DssDisabled(), 0);
    ctx->RSSetState(m_dev.RsNone());
    ctx->OMSetBlendState(m_dev.BsOpaque(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(sh.fullVS, nullptr, 0);

    // 1. Raw SSAO
    ID3D11RenderTargetView* rtvRaw = m_dev.SsaoRaw().rtv;
    ctx->OMSetRenderTargets(1, &rtvRaw, nullptr);
    SetViewport(ctx, m_dev.SsaoRaw().w, m_dev.SsaoRaw().h);
    ID3D11ShaderResourceView* srvs1[2] = {m_dev.SceneDepthSRV(), m_dev.ViewNormal().srv};
    ctx->PSSetShaderResources(0, 2, srvs1);
    ctx->PSSetShader(sh.ssaoPS, nullptr, 0);
    ctx->Draw(3, 0);

    // 2. Bilateral Blur
    ID3D11RenderTargetView* rtvBlur = m_dev.SsaoBlur().rtv;
    ctx->OMSetRenderTargets(1, &rtvBlur, nullptr);
    ID3D11ShaderResourceView* srvs2[2] = {m_dev.SsaoRaw().srv, m_dev.SceneDepthSRV()};
    ctx->PSSetShaderResources(0, 2, srvs2);
    ctx->PSSetShader(sh.ssaoBlurPS, nullptr, 0);
    ctx->Draw(3, 0);
}

void Renderer::DrawPassBloom(const GraphicsConfig& cfg) {
    if (!cfg.enableBloom) return;

    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();
    ctx->OMSetDepthStencilState(m_dev.DssDisabled(), 0);
    ctx->RSSetState(m_dev.RsNone());
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(sh.fullVS, nullptr, 0);
    SetViewport(ctx, m_dev.BloomBright().w, m_dev.BloomBright().h);

    ID3D11RenderTargetView* rtvB = m_dev.BloomBright().rtv;
    ctx->OMSetRenderTargets(1, &rtvB, nullptr);
    ID3D11ShaderResourceView* hdrSrv = m_dev.HdrScene().srv;
    ctx->PSSetShaderResources(0, 1, &hdrSrv);
    ctx->PSSetShader(sh.bloomBrightPS, nullptr, 0);
    ctx->Draw(3, 0);

    ID3D11RenderTargetView* rtvPing = m_dev.BloomPing().rtv;
    ctx->OMSetRenderTargets(1, &rtvPing, nullptr);
    ID3D11ShaderResourceView* brightSrv = m_dev.BloomBright().srv;
    ctx->PSSetShaderResources(0, 1, &brightSrv);
    ctx->PSSetShader(sh.bloomBlurHPS, nullptr, 0);
    ctx->Draw(3, 0);

    ID3D11RenderTargetView* rtvPong = m_dev.BloomPong().rtv;
    ctx->OMSetRenderTargets(1, &rtvPong, nullptr);
    ID3D11ShaderResourceView* pingSrv = m_dev.BloomPing().srv;
    ctx->PSSetShaderResources(0, 1, &pingSrv);
    ctx->PSSetShader(sh.bloomBlurVPS, nullptr, 0);
    ctx->Draw(3, 0);
}

void Renderer::DrawPassComposite() {
    ID3D11DeviceContext* ctx = m_dev.Ctx();
    const ShaderSet& sh = m_shaders.Get();

    ID3D11RenderTargetView* back = m_dev.BackbufferRTV();
    ctx->OMSetRenderTargets(1, &back, nullptr);
    SetViewport(ctx, m_dev.WindowWidth(), m_dev.WindowHeight());
    ctx->OMSetDepthStencilState(m_dev.DssDisabled(), 0);
    ctx->RSSetState(m_dev.RsNone());
    ctx->OMSetBlendState(m_dev.BsOpaque(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(sh.fullVS, nullptr, 0);
    ctx->PSSetShader(sh.compositePS, nullptr, 0);

    ID3D11ShaderResourceView* srvs[4] = {
        m_dev.HdrScene().srv,
        m_dev.SsaoBlur().srv ? m_dev.SsaoBlur().srv : m_texFactory.DefaultWhite(),
        m_dev.BloomPong().srv ? m_dev.BloomPong().srv : m_texFactory.DefaultBlack(),
        m_dev.SceneDepthSRV()
    };
    ctx->PSSetShaderResources(0, 4, srvs);
    ctx->Draw(3, 0);

    ID3D11ShaderResourceView* nullSrvs[4]{};
    ctx->PSSetShaderResources(0, 4, nullSrvs);
}

void Renderer::Present(const GraphicsConfig& cfg) {
    if (!m_dev.SwapChain()) return;
    m_dev.SwapChain()->Present(cfg.vsync ? 1 : 0, 0);

    if (!cfg.vsync && cfg.fpsLimit > 0 && m_qpcFreq > 0) {
        double targetSec = 1.0 / static_cast<double>(cfg.fpsLimit);
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        double elapsed = static_cast<double>(now.QuadPart - m_lastPresentQpc) / static_cast<double>(m_qpcFreq);
        if (elapsed < targetSec) {
            double remMs = (targetSec - elapsed) * 1000.0;
            if (remMs > 2.0) Sleep(static_cast<DWORD>(remMs - 1.5));
            do {
                QueryPerformanceCounter(&now);
                elapsed = static_cast<double>(now.QuadPart - m_lastPresentQpc) / static_cast<double>(m_qpcFreq);
            } while (elapsed < targetSec);
        }
        m_lastPresentQpc = now.QuadPart;
    } else {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        m_lastPresentQpc = now.QuadPart;
    }
}

} // namespace eng
