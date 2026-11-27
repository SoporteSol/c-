#pragma once

#include "engine/core/GraphicsConfig.h"

#include <d3d11.h>
#include <dxgi.h>
#include <string>

namespace eng {

struct RenderTarget2D {
    ID3D11Texture2D*          tex = nullptr;
    ID3D11RenderTargetView*   rtv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    int                       w   = 0;
    int                       h   = 0;

    void Release() {
        if (srv) { srv->Release(); srv = nullptr; }
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }
        w = h = 0;
    }
};

class RenderDevice {
public:
    bool Init(HWND hwnd, int width, int height, const GraphicsConfig& cfg);
    void Shutdown();

    void EnsureTargetsMatch(int windowW, int windowH, const GraphicsConfig& cfg);

    ID3D11Device*             Dev() const { return m_dev; }
    ID3D11DeviceContext*      Ctx() const { return m_ctx; }
    IDXGISwapChain*           SwapChain() const { return m_swapChain; }

    ID3D11RenderTargetView*   BackbufferRTV() const { return m_backbufferRTV; }
    const RenderTarget2D&     HdrScene() const { return m_hdrScene; }
    const RenderTarget2D&     ViewNormal() const { return m_viewNormal; }
    const RenderTarget2D&     SsaoRaw() const { return m_ssaoRaw; }
    const RenderTarget2D&     SsaoBlur() const { return m_ssaoBlur; }
    const RenderTarget2D&     BloomBright() const { return m_bloomBright; }
    const RenderTarget2D&     BloomPing() const { return m_bloomPing; }
    const RenderTarget2D&     BloomPong() const { return m_bloomPong; }

    ID3D11DepthStencilView*   SceneDSV() const { return m_depthDSV; }
    ID3D11ShaderResourceView* SceneDepthSRV() const { return m_depthSRV; }

    ID3D11RasterizerState*    RsBack() const { return m_rsBack; }
    ID3D11RasterizerState*    RsNone() const { return m_rsNone; }
    ID3D11RasterizerState*    RsShadow() const { return m_rsShadow; }

    ID3D11DepthStencilState*  DssDefault() const { return m_dssDefault; }
    ID3D11DepthStencilState*  DssReadOnlyLessEqual() const { return m_dssReadLessEqual; }
    ID3D11DepthStencilState*  DssDisabled() const { return m_dssDisabled; }

    ID3D11BlendState*         BsOpaque() const { return m_bsOpaque; }
    ID3D11BlendState*         BsAlpha() const { return m_bsAlpha; }

    ID3D11SamplerState*       SampWrapAniso() const { return m_sampAniso; }
    ID3D11SamplerState*       SampLinearClamp() const { return m_sampLinearClamp; }
    ID3D11SamplerState*       SampPointClamp() const { return m_sampPointClamp; }
    ID3D11SamplerState*       SampShadowCmp() const { return m_sampShadowCmp; }

    int                       WindowWidth() const { return m_winW; }
    int                       WindowHeight() const { return m_winH; }
    int                       RenderWidth() const { return m_renderW; }
    int                       RenderHeight() const { return m_renderH; }
    const std::string&        AdapterName() const { return m_adapterName; }
    int                       AdapterVramMB() const { return m_adapterVramMB; }

private:
    bool CreateStates(int anisotropy);
    void ReleaseScaledTargets();
    void RebuildScaledTargets(int rw, int rh, int ssaoQuality);
    void RebuildBackbuffer(int ww, int wh);
    void RebuildAnisoSampler(int anisotropy);

    ID3D11Device*             m_dev = nullptr;
    ID3D11DeviceContext*      m_ctx = nullptr;
    IDXGISwapChain*           m_swapChain = nullptr;

    ID3D11RenderTargetView*   m_backbufferRTV = nullptr;
    RenderTarget2D            m_hdrScene;
    RenderTarget2D            m_viewNormal;
    RenderTarget2D            m_ssaoRaw;
    RenderTarget2D            m_ssaoBlur;
    RenderTarget2D            m_bloomBright;
    RenderTarget2D            m_bloomPing;
    RenderTarget2D            m_bloomPong;

    ID3D11Texture2D*          m_depthTex = nullptr;
    ID3D11DepthStencilView*   m_depthDSV = nullptr;
    ID3D11ShaderResourceView* m_depthSRV = nullptr;

    ID3D11RasterizerState*    m_rsBack = nullptr;
    ID3D11RasterizerState*    m_rsNone = nullptr;
    ID3D11RasterizerState*    m_rsShadow = nullptr;

    ID3D11DepthStencilState*  m_dssDefault = nullptr;
    ID3D11DepthStencilState*  m_dssReadLessEqual = nullptr;
    ID3D11DepthStencilState*  m_dssDisabled = nullptr;

    ID3D11BlendState*         m_bsOpaque = nullptr;
    ID3D11BlendState*         m_bsAlpha = nullptr;

    ID3D11SamplerState*       m_sampAniso = nullptr;
    ID3D11SamplerState*       m_sampLinearClamp = nullptr;
    ID3D11SamplerState*       m_sampPointClamp = nullptr;
    ID3D11SamplerState*       m_sampShadowCmp = nullptr;

    int         m_winW = 0;
    int         m_winH = 0;
    int         m_renderW = 0;
    int         m_renderH = 0;
    float       m_cachedScale = -1.0f;
    int         m_cachedSsaoQ = -1;
    int         m_cachedAniso = -1;

    std::string m_adapterName = "Unknown GPU";
    int         m_adapterVramMB = 0;
};

} // namespace eng
