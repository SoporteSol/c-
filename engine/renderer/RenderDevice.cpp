#include "engine/renderer/RenderDevice.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"

#include <algorithm>

namespace eng {

namespace {

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

bool CreateRT2D(ID3D11Device* dev, int w, int h, DXGI_FORMAT fmt, RenderTarget2D& out) {
    out.Release();
    if (w <= 0 || h <= 0) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, &out.tex)) || !out.tex) return false;
    if (FAILED(dev->CreateRenderTargetView(out.tex, nullptr, &out.rtv)) || !out.rtv) {
        out.Release();
        return false;
    }
    if (FAILED(dev->CreateShaderResourceView(out.tex, nullptr, &out.srv)) || !out.srv) {
        out.Release();
        return false;
    }
    out.w = w;
    out.h = h;
    return true;
}

std::string WideToUtf8(const WCHAR* ws) {
    if (!ws) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

bool RenderDevice::Init(HWND hwnd, int width, int height, const GraphicsConfig& cfg) {
    m_winW = std::max(width, 64);
    m_winH = std::max(height, 64);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = static_cast<UINT>(m_winW);
    sd.BufferDesc.Height = static_cast<UINT>(m_winH);
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    D3D_FEATURE_LEVEL chosen{};

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION,
        &sd, &m_swapChain, &m_dev, &chosen, &m_ctx
    );
    if (FAILED(hr) || !m_dev || !m_ctx || !m_swapChain) {
        Log::Error("D3D11CreateDeviceAndSwapChain failed (hr=0x%08X)", static_cast<unsigned>(hr));
        return false;
    }

    IDXGIDevice* dxgiDev = nullptr;
    if (SUCCEEDED(m_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev))) && dxgiDev) {
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
            DXGI_ADAPTER_DESC adesc{};
            if (SUCCEEDED(adapter->GetDesc(&adesc))) {
                m_adapterName = WideToUtf8(adesc.Description);
                m_adapterVramMB = static_cast<int>(adesc.DedicatedVideoMemory / (1024 * 1024));
            }
            adapter->Release();
        }
        dxgiDev->Release();
    }
    Log::Info("D3D11 Adapter: %s (VRAM=%d MB)", m_adapterName.c_str(), m_adapterVramMB);

    if (!CreateStates(cfg.anisotropy)) {
        Log::Error("Failed to create D3D11 pipeline states");
        return false;
    }

    RebuildBackbuffer(m_winW, m_winH);
    m_cachedScale = cfg.renderScale;
    m_cachedSsaoQ = cfg.ssaoQuality;
    int rw = std::max(160, static_cast<int>(m_winW * cfg.renderScale));
    int rh = std::max(120, static_cast<int>(m_winH * cfg.renderScale));
    RebuildScaledTargets(rw, rh, cfg.ssaoQuality);
    return (m_backbufferRTV != nullptr && m_hdrScene.rtv != nullptr && m_depthDSV != nullptr);
}

void RenderDevice::Shutdown() {
    if (m_ctx) m_ctx->ClearState();
    ReleaseScaledTargets();
    SafeRelease(m_backbufferRTV);

    SafeRelease(m_rsBack);
    SafeRelease(m_rsNone);
    SafeRelease(m_rsShadow);
    SafeRelease(m_dssDefault);
    SafeRelease(m_dssReadLessEqual);
    SafeRelease(m_dssDisabled);
    SafeRelease(m_bsOpaque);
    SafeRelease(m_bsAlpha);
    SafeRelease(m_sampAniso);
    SafeRelease(m_sampLinearClamp);
    SafeRelease(m_sampPointClamp);
    SafeRelease(m_sampShadowCmp);

    SafeRelease(m_swapChain);
    SafeRelease(m_ctx);
    SafeRelease(m_dev);
}

void RenderDevice::EnsureTargetsMatch(int windowW, int windowH, const GraphicsConfig& cfg) {
    if (windowW <= 0 || windowH <= 0 || !m_swapChain) return;

    if (windowW != m_winW || windowH != m_winH) {
        m_winW = windowW;
        m_winH = windowH;
        RebuildBackbuffer(m_winW, m_winH);
    }

    int rw = std::max(160, static_cast<int>(m_winW * cfg.renderScale));
    int rh = std::max(120, static_cast<int>(m_winH * cfg.renderScale));
    if (rw != m_renderW || rh != m_renderH || cfg.ssaoQuality != m_cachedSsaoQ) {
        m_cachedScale = cfg.renderScale;
        m_cachedSsaoQ = cfg.ssaoQuality;
        RebuildScaledTargets(rw, rh, cfg.ssaoQuality);
    }

    if (cfg.anisotropy != m_cachedAniso) {
        RebuildAnisoSampler(cfg.anisotropy);
    }
}

void RenderDevice::RebuildBackbuffer(int ww, int wh) {
    if (!m_swapChain || !m_dev) return;
    if (m_ctx) m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    SafeRelease(m_backbufferRTV);

    m_swapChain->ResizeBuffers(0, static_cast<UINT>(ww), static_cast<UINT>(wh), DXGI_FORMAT_UNKNOWN, 0);
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) && back) {
        m_dev->CreateRenderTargetView(back, nullptr, &m_backbufferRTV);
        back->Release();
    }
}

void RenderDevice::ReleaseScaledTargets() {
    m_hdrScene.Release();
    m_viewNormal.Release();
    m_ssaoRaw.Release();
    m_ssaoBlur.Release();
    m_bloomBright.Release();
    m_bloomPing.Release();
    m_bloomPong.Release();
    SafeRelease(m_depthSRV);
    SafeRelease(m_depthDSV);
    SafeRelease(m_depthTex);
    m_renderW = 0;
    m_renderH = 0;
}

void RenderDevice::RebuildScaledTargets(int rw, int rh, int ssaoQuality) {
    ReleaseScaledTargets();
    if (!m_dev) return;

    m_renderW = rw;
    m_renderH = rh;

    CreateRT2D(m_dev, rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT, m_hdrScene);
    CreateRT2D(m_dev, rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT, m_viewNormal);

    D3D11_TEXTURE2D_DESC dd{};
    dd.Width = static_cast<UINT>(rw);
    dd.Height = static_cast<UINT>(rh);
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_R24G8_TYPELESS;
    dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(m_dev->CreateTexture2D(&dd, nullptr, &m_depthTex)) && m_depthTex) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
        dsvd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        m_dev->CreateDepthStencilView(m_depthTex, &dsvd, &m_depthDSV);

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MipLevels = 1;
        m_dev->CreateShaderResourceView(m_depthTex, &srvd, &m_depthSRV);
    }

    int aoDiv = (ssaoQuality >= 2) ? 1 : 2;
    int aoW = std::max(64, rw / aoDiv);
    int aoH = std::max(64, rh / aoDiv);
    CreateRT2D(m_dev, aoW, aoH, DXGI_FORMAT_R8_UNORM, m_ssaoRaw);
    CreateRT2D(m_dev, aoW, aoH, DXGI_FORMAT_R8_UNORM, m_ssaoBlur);

    int bW = std::max(32, rw / 4);
    int bH = std::max(32, rh / 4);
    CreateRT2D(m_dev, bW, bH, DXGI_FORMAT_R16G16B16A16_FLOAT, m_bloomBright);
    CreateRT2D(m_dev, bW, bH, DXGI_FORMAT_R16G16B16A16_FLOAT, m_bloomPing);
    CreateRT2D(m_dev, bW, bH, DXGI_FORMAT_R16G16B16A16_FLOAT, m_bloomPong);

    Log::Info("RenderTargets rebuilt: %dx%d (window=%dx%d, ssao=%dx%d, bloom=%dx%d)",
              rw, rh, m_winW, m_winH, aoW, aoH, bW, bH);
}

void RenderDevice::RebuildAnisoSampler(int anisotropy) {
    SafeRelease(m_sampAniso);
    m_cachedAniso = ClampInt(anisotropy, 1, 16);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = (m_cachedAniso > 1) ? D3D11_FILTER_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxAnisotropy = static_cast<UINT>(m_cachedAniso);
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    m_dev->CreateSamplerState(&sd, &m_sampAniso);
}

bool RenderDevice::CreateStates(int anisotropy) {
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_BACK;
    rs.DepthClipEnable = TRUE;
    if (FAILED(m_dev->CreateRasterizerState(&rs, &m_rsBack))) return false;

    rs.CullMode = D3D11_CULL_NONE;
    if (FAILED(m_dev->CreateRasterizerState(&rs, &m_rsNone))) return false;

    D3D11_RASTERIZER_DESC rss{};
    rss.FillMode = D3D11_FILL_SOLID;
    rss.CullMode = D3D11_CULL_BACK;
    rss.DepthBias = 650;
    rss.SlopeScaledDepthBias = 2.0f;
    rss.DepthBiasClamp = 0.02f;
    rss.DepthClipEnable = TRUE;
    if (FAILED(m_dev->CreateRasterizerState(&rss, &m_rsShadow))) return false;

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ds.DepthFunc = D3D11_COMPARISON_LESS;
    if (FAILED(m_dev->CreateDepthStencilState(&ds, &m_dssDefault))) return false;

    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(m_dev->CreateDepthStencilState(&ds, &m_dssReadLessEqual))) return false;

    ds.DepthEnable = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_dev->CreateDepthStencilState(&ds, &m_dssDisabled))) return false;

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bd.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(m_dev->CreateBlendState(&bd, &m_bsOpaque))) return false;

    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (FAILED(m_dev->CreateBlendState(&bd, &m_bsAlpha))) return false;

    RebuildAnisoSampler(anisotropy);

    D3D11_SAMPLER_DESC lc{};
    lc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    lc.AddressU = lc.AddressV = lc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    lc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(m_dev->CreateSamplerState(&lc, &m_sampLinearClamp))) return false;

    D3D11_SAMPLER_DESC pc{};
    pc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    pc.AddressU = pc.AddressV = pc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    pc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(m_dev->CreateSamplerState(&pc, &m_sampPointClamp))) return false;

    D3D11_SAMPLER_DESC sc{};
    sc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sc.AddressU = sc.AddressV = sc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(m_dev->CreateSamplerState(&sc, &m_sampShadowCmp))) return false;

    return true;
}

} // namespace eng
