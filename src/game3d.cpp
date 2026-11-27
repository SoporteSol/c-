#define NOMINMAX
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <tchar.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// ============================================================
// Matemáticas 3D portables (sin depender de DirectXMath.h)
// ============================================================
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

    static Mat4 RotationX(float angle) {
        Mat4 r = Identity();
        float c = cosf(angle), s = sinf(angle);
        r.m[1][1] = c;  r.m[1][2] = s;
        r.m[2][1] = -s; r.m[2][2] = c;
        return r;
    }

    static Mat4 RotationY(float angle) {
        Mat4 r = Identity();
        float c = cosf(angle), s = sinf(angle);
        r.m[0][0] = c; r.m[0][2] = -s;
        r.m[2][0] = s; r.m[2][2] = c;
        return r;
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
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j] + m[i][3] * o.m[3][j];
            }
        }
        return r;
    }

    Mat4 Transpose() const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[j][i];
        return r;
    }
};

// ============================================================
// DirectX 11 core
// ============================================================
ID3D11Device*            g_pd3dDevice           = nullptr;
ID3D11DeviceContext*     g_pd3dDeviceContext    = nullptr;
IDXGISwapChain*          g_pSwapChain           = nullptr;
ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;
ID3D11Texture2D*         g_depthStencilBuffer   = nullptr;
ID3D11DepthStencilView*  g_depthStencilView     = nullptr;
ID3D11DepthStencilState* g_depthStencilState    = nullptr;
ID3D11RasterizerState*   g_rasterizerState      = nullptr;

ID3D11VertexShader*      g_vertexShader         = nullptr;
ID3D11PixelShader*       g_pixelShader          = nullptr;
ID3D11InputLayout*       g_inputLayout          = nullptr;
ID3D11Buffer*            g_constantBuffer       = nullptr;
ID3D11Buffer*            g_cubeVB               = nullptr;
ID3D11Buffer*            g_cubeIB               = nullptr;

bool  g_SwapChainOccluded = false;
UINT  g_ResizeWidth       = 0;
UINT  g_ResizeHeight      = 0;
UINT  g_ScreenWidth       = 1280;
UINT  g_ScreenHeight      = 720;

struct Vertex3D {
    Vec3 pos;
    Vec3 normal;
};

struct alignas(16) ConstantBufferData {
    Mat4 world;
    Mat4 viewProj;
    Vec4 color;
    Vec4 lightDir;
};

const char* kShaderSource = R"(
cbuffer CB : register(b0) {
    matrix World;
    matrix ViewProj;
    float4 ObjectColor;
    float4 LightDir;
};

struct VS_IN {
    float3 pos : POSITION;
    float3 norm : NORMAL;
};

struct PS_IN {
    float4 pos : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float3 worldPos : TEXCOORD1;
};

PS_IN VS(VS_IN input) {
    PS_IN output;
    float4 wp = mul(float4(input.pos, 1.0f), World);
    output.worldPos = wp.xyz;
    output.pos = mul(wp, ViewProj);
    output.worldNorm = normalize(mul(input.norm, (float3x3)World));
    return output;
}

float4 PS(PS_IN input) : SV_TARGET {
    float3 N = normalize(input.worldNorm);
    float3 L = normalize(-LightDir.xyz);
    float diff = max(dot(N, L), 0.0f);
    float ambient = 0.28f;
    float rim = pow(1.0f - abs(N.y), 2.0f) * 0.14f;
    float3 lit = ObjectColor.rgb * (ambient + diff * 0.78f) + ObjectColor.rgb * rim;

    float dist = length(input.worldPos);
    float fog = saturate((dist - 18.0f) / 48.0f);
    float3 fogColor = float3(0.03f, 0.04f, 0.08f);
    lit = lerp(lit, fogColor, fog * 0.75f);

    return float4(lit, ObjectColor.a);
}
)";

void CreateRenderTargetAndDepth(UINT width, UINT height) {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width              = width;
    depthDesc.Height             = height;
    depthDesc.MipLevels          = 1;
    depthDesc.ArraySize          = 1;
    depthDesc.Format             = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDesc.SampleDesc.Count   = 1;
    depthDesc.Usage              = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags          = D3D11_BIND_DEPTH_STENCIL;

    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&depthDesc, nullptr, &g_depthStencilBuffer)) && g_depthStencilBuffer) {
        g_pd3dDevice->CreateDepthStencilView(g_depthStencilBuffer, nullptr, &g_depthStencilView);
    }
}

void CleanupRenderTargetAndDepth() {
    if (g_depthStencilView)     { g_depthStencilView->Release();     g_depthStencilView = nullptr; }
    if (g_depthStencilBuffer)   { g_depthStencilBuffer->Release();   g_depthStencilBuffer = nullptr; }
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

bool Init3DPipeline() {
    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errBlob = nullptr;

    if (FAILED(D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr, "VS", "vs_4_0", 0, 0, &vsBlob, &errBlob))) {
        if (errBlob) errBlob->Release();
        return false;
    }
    if (FAILED(D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr, "PS", "ps_4_0", 0, 0, &psBlob, &errBlob))) {
        vsBlob->Release();
        if (errBlob) errBlob->Release();
        return false;
    }

    g_pd3dDevice->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &g_vertexShader);
    g_pd3dDevice->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &g_pixelShader);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_pd3dDevice->CreateInputLayout(layout, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &g_inputLayout);
    vsBlob->Release();
    psBlob->Release();

    const Vertex3D vertices[] = {
        { {-0.5f,-0.5f, 0.5f}, { 0, 0, 1} }, { { 0.5f,-0.5f, 0.5f}, { 0, 0, 1} },
        { { 0.5f, 0.5f, 0.5f}, { 0, 0, 1} }, { {-0.5f, 0.5f, 0.5f}, { 0, 0, 1} },
        { { 0.5f,-0.5f,-0.5f}, { 0, 0,-1} }, { {-0.5f,-0.5f,-0.5f}, { 0, 0,-1} },
        { {-0.5f, 0.5f,-0.5f}, { 0, 0,-1} }, { { 0.5f, 0.5f,-0.5f}, { 0, 0,-1} },
        { {-0.5f, 0.5f, 0.5f}, { 0, 1, 0} }, { { 0.5f, 0.5f, 0.5f}, { 0, 1, 0} },
        { { 0.5f, 0.5f,-0.5f}, { 0, 1, 0} }, { {-0.5f, 0.5f,-0.5f}, { 0, 1, 0} },
        { {-0.5f,-0.5f,-0.5f}, { 0,-1, 0} }, { { 0.5f,-0.5f,-0.5f}, { 0,-1, 0} },
        { { 0.5f,-0.5f, 0.5f}, { 0,-1, 0} }, { {-0.5f,-0.5f, 0.5f}, { 0,-1, 0} },
        { { 0.5f,-0.5f, 0.5f}, { 1, 0, 0} }, { { 0.5f,-0.5f,-0.5f}, { 1, 0, 0} },
        { { 0.5f, 0.5f,-0.5f}, { 1, 0, 0} }, { { 0.5f, 0.5f, 0.5f}, { 1, 0, 0} },
        { {-0.5f,-0.5f,-0.5f}, {-1, 0, 0} }, { {-0.5f,-0.5f, 0.5f}, {-1, 0, 0} },
        { {-0.5f, 0.5f, 0.5f}, {-1, 0, 0} }, { {-0.5f, 0.5f,-0.5f}, {-1, 0, 0} },
    };

    const UINT indices[] = {
         0, 1, 2,  0, 2, 3,
         4, 5, 6,  4, 6, 7,
         8, 9,10,  8,10,11,
        12,13,14, 12,14,15,
        16,17,18, 16,18,19,
        20,21,22, 20,22,23
    };

    D3D11_BUFFER_DESC vbd{};
    vbd.Usage     = D3D11_USAGE_DEFAULT;
    vbd.ByteWidth = sizeof(vertices);
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{ vertices, 0, 0 };
    g_pd3dDevice->CreateBuffer(&vbd, &vsd, &g_cubeVB);

    D3D11_BUFFER_DESC ibd{};
    ibd.Usage     = D3D11_USAGE_DEFAULT;
    ibd.ByteWidth = sizeof(indices);
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{ indices, 0, 0 };
    g_pd3dDevice->CreateBuffer(&ibd, &isd, &g_cubeIB);

    D3D11_BUFFER_DESC cbd{};
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.ByteWidth      = sizeof(ConstantBufferData);
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&cbd, nullptr, &g_constantBuffer);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable    = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc      = D3D11_COMPARISON_LESS;
    g_pd3dDevice->CreateDepthStencilState(&dsd, &g_depthStencilState);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_BACK;
    g_pd3dDevice->CreateRasterizerState(&rd, &g_rasterizerState);

    return true;
}

void Cleanup3DPipeline() {
    if (g_rasterizerState)   { g_rasterizerState->Release();   g_rasterizerState = nullptr; }
    if (g_depthStencilState) { g_depthStencilState->Release(); g_depthStencilState = nullptr; }
    if (g_constantBuffer)    { g_constantBuffer->Release();    g_constantBuffer = nullptr; }
    if (g_cubeIB)            { g_cubeIB->Release();            g_cubeIB = nullptr; }
    if (g_cubeVB)            { g_cubeVB->Release();            g_cubeVB = nullptr; }
    if (g_inputLayout)       { g_inputLayout->Release();       g_inputLayout = nullptr; }
    if (g_pixelShader)       { g_pixelShader->Release();       g_pixelShader = nullptr; }
    if (g_vertexShader)      { g_vertexShader->Release();      g_vertexShader = nullptr; }
}

bool CreateDeviceD3D(HWND hWnd, UINT width, UINT height) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount                        = 2;
    sd.BufferDesc.Width                   = width;
    sd.BufferDesc.Height                  = height;
    sd.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 120;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags                              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                       = hWnd;
    sd.SampleDesc.Count                   = 1;
    sd.Windowed                           = TRUE;
    sd.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        featureLevelArray, 2, D3D11_SDK_VERSION,
        &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
    );

    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            featureLevelArray, 2, D3D11_SDK_VERSION,
            &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
        );
    }

    if (res != S_OK) return false;
    CreateRenderTargetAndDepth(width, height);
    return Init3DPipeline();
}

void CleanupDeviceD3D() {
    Cleanup3DPipeline();
    CleanupRenderTargetAndDepth();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)        { g_pd3dDevice->Release();        g_pd3dDevice = nullptr; }
}

void DrawBox3D(const Mat4& world, const Mat4& viewProj, const Vec4& color) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        auto* cb = static_cast<ConstantBufferData*>(mapped.pData);
        cb->world    = world.Transpose();
        cb->viewProj = viewProj.Transpose();
        cb->color    = color;
        cb->lightDir = {-0.45f, -0.80f, -0.35f, 0.0f};
        g_pd3dDeviceContext->Unmap(g_constantBuffer, 0);
    }
    g_pd3dDeviceContext->DrawIndexed(36, 0, 0);
}

struct TargetCube {
    Vec3  pos;
    float radius = 0.85f;
    float phase  = 0.0f;
    Vec4  color;
};

struct LaserBolt {
    Vec3  pos;
    Vec3  vel;
    float life = 0.0f;
};

bool RaySphereHit(const Vec3& rayOrigin, const Vec3& rayDir, const Vec3& center, float radius, float& outDist) {
    Vec3 oc = rayOrigin - center;
    float b = Dot(oc, rayDir);
    float c = Dot(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc < 0.0f) return false;
    float t = -b - sqrtf(disc);
    if (t < 0.0f) t = -b + sqrtf(disc);
    if (t < 0.0f) return false;
    outDist = t;
    return true;
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return true;
    }

    switch (msg) {
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_ResizeWidth  = static_cast<UINT>(LOWORD(lParam));
            g_ResizeHeight = static_cast<UINT>(HIWORD(lParam));
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    float mainScale = ImGui_ImplWin32_GetDpiScaleForMonitor(
        MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY)
    );

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"NeonArena3DClass";
    RegisterClassExW(&wc);

    g_ScreenWidth  = static_cast<UINT>(1280 * mainScale);
    g_ScreenHeight = static_cast<UINT>(720 * mainScale);

    HWND hwnd = CreateWindowW(
        wc.lpszClassName,
        L"NEON ARENA 3D - C++ DirectX 11 (120 FPS)",
        WS_OVERLAPPEDWINDOW,
        80, 60,
        static_cast<int>(g_ScreenWidth),
        static_cast<int>(g_ScreenHeight),
        nullptr, nullptr, wc.hInstance, nullptr
    );

    RECT rc{};
    GetClientRect(hwnd, &rc);
    g_ScreenWidth  = std::max<UINT>(1, rc.right - rc.left);
    g_ScreenHeight = std::max<UINT>(1, rc.bottom - rc.top);

    if (!CreateDeviceD3D(hwnd, g_ScreenWidth, g_ScreenHeight)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 16.0f;
    ImGui::GetStyle().FrameRounding = 8.0f;
    ImGui::GetStyle().ScaleAllSizes(mainScale);
    ImGui::GetStyle().FontScaleDpi = mainScale;

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    HANDLE frameTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    constexpr auto kFrameDuration = std::chrono::microseconds(8333); // 120 FPS

    std::mt19937 rng(std::random_device{}());
    auto randFloat = [&](float a, float b) {
        return std::uniform_real_distribution<float>(a, b)(rng);
    };

    Vec3 camPos(0.0f, 1.8f, -10.0f);
    float camYaw   = 0.0f;
    float camPitch = 0.0f;
    float velY     = 0.0f;
    bool  grounded = true;

    bool playing   = false;
    int  score     = 0;
    int  combo     = 0;
    float hitFlash = 0.0f;
    float sensitivity = 0.0024f;

    std::vector<TargetCube> targets;
    auto spawnTarget = [&]() {
        TargetCube t;
        t.pos = {randFloat(-14.0f, 14.0f), randFloat(1.4f, 5.5f), randFloat(-14.0f, 14.0f)};
        t.phase = randFloat(0.0f, 6.28f);
        t.radius = 0.90f;
        const Vec4 palette[] = {
            {0.54f, 0.71f, 1.00f, 1.0f},
            {0.79f, 0.72f, 1.00f, 1.0f},
            {0.36f, 0.94f, 0.62f, 1.0f},
            {1.00f, 0.42f, 0.48f, 1.0f}
        };
        t.color = palette[rng() % 4];
        targets.push_back(t);
    };
    for (int i = 0; i < 8; ++i) spawnTarget();

    std::vector<LaserBolt> bolts;

    bool prevEsc = false;
    bool prevLmb = false;
    POINT lastCenter{};

    auto setCursorLock = [&](bool lock) {
        playing = lock;
        if (lock) {
            RECT r{};
            GetClientRect(hwnd, &r);
            POINT c{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
            ClientToScreen(hwnd, &c);
            lastCenter = c;
            SetCursorPos(c.x, c.y);
            ShowCursor(FALSE);
        } else {
            ShowCursor(TRUE);
        }
    };

    bool running = true;
    while (running) {
        const auto frameStart = std::chrono::steady_clock::now();

        MSG msg;
        while (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(8);
            continue;
        }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTargetAndDepth();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ScreenWidth  = g_ResizeWidth;
            g_ScreenHeight = g_ResizeHeight;
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTargetAndDepth(g_ScreenWidth, g_ScreenHeight);
        }

        const float dt = std::min(io.DeltaTime, 0.05f);
        const float timeSec = static_cast<float>(ImGui::GetTime());

        bool curEsc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (curEsc && !prevEsc && playing) {
            setCursorLock(false);
        }
        prevEsc = curEsc;

        Vec3 forwardVec(sinf(camYaw) * cosf(camPitch), sinf(camPitch), cosf(camYaw) * cosf(camPitch));
        if (playing && GetForegroundWindow() == hwnd) {
            POINT curPos{};
            GetCursorPos(&curPos);
            camYaw   += static_cast<float>(curPos.x - lastCenter.x) * sensitivity;
            camPitch -= static_cast<float>(curPos.y - lastCenter.y) * sensitivity;
            camPitch  = std::clamp(camPitch, -1.45f, 1.45f);
            SetCursorPos(lastCenter.x, lastCenter.y);

            forwardVec = Vec3(sinf(camYaw) * cosf(camPitch), sinf(camPitch), cosf(camYaw) * cosf(camPitch));
            Vec3 flatFwd = Normalize(Vec3(sinf(camYaw), 0.0f, cosf(camYaw)));
            Vec3 right   = Normalize(Cross({0.0f, 1.0f, 0.0f}, flatFwd));

            float moveSpeed = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 13.5f : 8.5f;
            Vec3 move;
            if (GetAsyncKeyState('W') & 0x8000) move = move + flatFwd;
            if (GetAsyncKeyState('S') & 0x8000) move = move - flatFwd;
            if (GetAsyncKeyState('D') & 0x8000) move = move + right;
            if (GetAsyncKeyState('A') & 0x8000) move = move - right;

            if (Dot(move, move) > 0.001f) {
                move = Normalize(move) * (moveSpeed * dt);
                camPos.x = std::clamp(camPos.x + move.x, -18.5f, 18.5f);
                camPos.z = std::clamp(camPos.z + move.z, -18.5f, 18.5f);
            }

            if ((GetAsyncKeyState(VK_SPACE) & 0x8000) && grounded) {
                velY = 7.8f;
                grounded = false;
            }
            velY -= 19.6f * dt;
            camPos.y += velY * dt;
            if (camPos.y <= 1.8f) {
                camPos.y = 1.8f;
                velY = 0.0f;
                grounded = true;
            }

            bool curLmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            if (curLmb && !prevLmb) {
                Vec3 rayDir = Normalize(forwardVec);

                LaserBolt bolt;
                bolt.pos  = camPos + rayDir * 0.8f - Vec3(0.0f, 0.12f, 0.0f);
                bolt.vel  = rayDir * 55.0f;
                bolt.life = 0.45f;
                bolts.push_back(bolt);

                int hitIdx = -1;
                float bestDist = 1e9f;
                for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
                    float d = 0.0f;
                    if (RaySphereHit(camPos, rayDir, targets[i].pos, targets[i].radius * 1.15f, d) && d < bestDist) {
                        bestDist = d;
                        hitIdx = i;
                    }
                }
                if (hitIdx >= 0) {
                    ++combo;
                    score += 100 * std::min(combo, 5);
                    hitFlash = 1.0f;
                    targets.erase(targets.begin() + hitIdx);
                    spawnTarget();
                } else {
                    combo = 0;
                }
            }
            prevLmb = curLmb;
        }

        for (int i = static_cast<int>(bolts.size()) - 1; i >= 0; --i) {
            bolts[i].pos = bolts[i].pos + bolts[i].vel * dt;
            bolts[i].life -= dt;
            if (bolts[i].life <= 0.0f) bolts.erase(bolts.begin() + i);
        }
        hitFlash = std::max(0.0f, hitFlash - dt * 5.0f);

        // ============================================================
        // 1. RENDERIZADO 3D EN DIRECTX 11
        // ============================================================
        const float bgClear[4] = { 0.03f, 0.04f, 0.08f, 1.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, g_depthStencilView);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, bgClear);
        g_pd3dDeviceContext->ClearDepthStencilView(g_depthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(g_ScreenWidth), static_cast<float>(g_ScreenHeight), 0.0f, 1.0f };
        g_pd3dDeviceContext->RSSetViewports(1, &vp);
        g_pd3dDeviceContext->RSSetState(g_rasterizerState);
        g_pd3dDeviceContext->OMSetDepthStencilState(g_depthStencilState, 0);

        UINT stride = sizeof(Vertex3D), offset = 0;
        g_pd3dDeviceContext->IASetInputLayout(g_inputLayout);
        g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_cubeVB, &stride, &offset);
        g_pd3dDeviceContext->IASetIndexBuffer(g_cubeIB, DXGI_FORMAT_R32_UINT, 0);
        g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_pd3dDeviceContext->VSSetShader(g_vertexShader, nullptr, 0);
        g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_constantBuffer);
        g_pd3dDeviceContext->PSSetShader(g_pixelShader, nullptr, 0);
        g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_constantBuffer);

        Mat4 view = Mat4::LookToLH(camPos, forwardVec, {0.0f, 1.0f, 0.0f});
        float aspect = static_cast<float>(g_ScreenWidth) / static_cast<float>(std::max<UINT>(1, g_ScreenHeight));
        Mat4 proj = Mat4::PerspectiveFovLH(75.0f * (3.14159265f / 180.0f), aspect, 0.1f, 120.0f);
        Mat4 viewProj = view * proj;

        // Suelo
        DrawBox3D(Mat4::Scaling(40.0f, 0.5f, 40.0f) * Mat4::Translation(0.0f, -0.25f, 0.0f), viewProj, {0.10f, 0.13f, 0.20f, 1.0f});

        // Pilares
        for (int i = 0; i < 4; ++i) {
            float sx = (i % 2 == 0) ? -16.0f : 16.0f;
            float sz = (i < 2) ? -16.0f : 16.0f;
            DrawBox3D(Mat4::Scaling(1.6f, 8.0f, 1.6f) * Mat4::Translation(sx, 4.0f, sz), viewProj, {0.18f, 0.24f, 0.38f, 1.0f});
        }

        // Objetivos 3D
        for (const auto& t : targets) {
            float bob = sinf(timeSec * 2.2f + t.phase) * 0.35f;
            Mat4 rot = Mat4::RotationY(timeSec * 1.4f + t.phase) * Mat4::RotationX(timeSec * 0.9f);
            Mat4 tr  = Mat4::Translation(t.pos.x, t.pos.y + bob, t.pos.z);
            DrawBox3D(Mat4::Scaling(1.1f, 1.1f, 1.1f) * rot * tr, viewProj, t.color);
        }

        // Proyectiles láser
        for (const auto& b : bolts) {
            DrawBox3D(Mat4::Scaling(0.14f, 0.14f, 0.14f) * Mat4::Translation(b.pos.x, b.pos.y, b.pos.z), viewProj, {0.65f, 0.85f, 1.0f, 1.0f});
        }

        // ============================================================
        // 2. HUD & MENU CON DEAR IMGUI
        // ============================================================
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        ImVec2 sc(static_cast<float>(g_ScreenWidth) * 0.5f, static_cast<float>(g_ScreenHeight) * 0.5f);

        if (playing) {
            ImU32 crossCol = hitFlash > 0.1f ? IM_COL32(255, 110, 130, 255) : IM_COL32(240, 246, 255, 220);
            float sz = 8.0f + hitFlash * 5.0f;
            bg->AddLine(ImVec2(sc.x - sz, sc.y), ImVec2(sc.x - 3.0f, sc.y), crossCol, 1.8f);
            bg->AddLine(ImVec2(sc.x + 3.0f, sc.y), ImVec2(sc.x + sz, sc.y), crossCol, 1.8f);
            bg->AddLine(ImVec2(sc.x, sc.y - sz), ImVec2(sc.x, sc.y - 3.0f), crossCol, 1.8f);
            bg->AddLine(ImVec2(sc.x, sc.y + 3.0f), ImVec2(sc.x, sc.y + sz), crossCol, 1.8f);
        }

        ImGui::SetNextWindowPos(ImVec2(18, 18), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##HUD", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs);
        ImGui::Text("NEON ARENA 3D  |  %.0f FPS", io.Framerate);
        ImGui::Text("Puntos: %d   Combo: x%d", score, std::max(1, combo));
        ImGui::End();

        if (!playing) {
            ImGui::SetNextWindowPos(sc, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(380 * mainScale, 260 * mainScale), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.75f);
            if (ImGui::Begin("##Menu3D", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
                ImGui::Text("NEON ARENA 3D (DirectX 11)");
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextDisabled("Controles:");
                ImGui::BulletText("W A S D : Moverse");
                ImGui::BulletText("Espacio : Saltar  |  Shift : Correr");
                ImGui::BulletText("Mouse / Clic Izq : Apuntar y Disparar");
                ImGui::BulletText("ESC : Pausar / Liberar mouse");
                ImGui::Spacing();
                ImGui::SliderFloat("Sensibilidad", &sensitivity, 0.0008f, 0.0060f, "%.4f");
                ImGui::Spacing();
                if (ImGui::Button("Jugar", ImVec2(-1.0f, 36.0f * mainScale))) {
                    setCursorLock(true);
                }
            }
            ImGui::End();
        }

        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT hr = g_pSwapChain->Present(0, 0);
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);

        const auto elapsed = std::chrono::steady_clock::now() - frameStart;
        if (elapsed < kFrameDuration) {
            const auto remaining = kFrameDuration - elapsed;
            if (frameTimer) {
                LARGE_INTEGER dueTime{};
                dueTime.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100;
                if (dueTime.QuadPart < 0) {
                    SetWaitableTimer(frameTimer, &dueTime, 0, nullptr, nullptr, FALSE);
                    WaitForSingleObject(frameTimer, INFINITE);
                }
            }
        }
    }

    if (frameTimer) CloseHandle(frameTimer);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
