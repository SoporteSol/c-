#define NOMINMAX
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "imgui_internal.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <tchar.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <string>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// DirectX 11 state
ID3D11Device*           g_pd3dDevice           = nullptr;
ID3D11DeviceContext*    g_pd3dDeviceContext    = nullptr;
IDXGISwapChain*         g_pSwapChain           = nullptr;
bool                    g_SwapChainOccluded    = false;
UINT                    g_ResizeWidth          = 0;
UINT                    g_ResizeHeight         = 0;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

// Tokens de color
constexpr ImU32 kColText      = IM_COL32(242, 245, 251, 255);
constexpr ImU32 kColTextDim   = IM_COL32(154, 166, 190, 255);
constexpr ImU32 kColTextMute  = IM_COL32(102, 113, 138, 255);
constexpr ImU32 kColStroke    = IM_COL32(255, 255, 255, 26);
constexpr ImU32 kColStrokeHi  = IM_COL32(255, 255, 255, 56);
constexpr ImU32 kColAccent    = IM_COL32(122, 162, 255, 255);
constexpr ImU32 kColAccentDim = IM_COL32(122, 162, 255, 80);

inline float SmoothStep(float current, float target, float speed, float dt) {
    return current + (target - current) * std::clamp(speed * dt, 0.0f, 1.0f);
}

void ToggleClickability(HWND hwnd, bool clickable) {
    if (!hwnd) return;
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (clickable) {
        exStyle &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
        SetForegroundWindow(hwnd);
    } else {
        exStyle |= WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
    }
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
}

// Devuelve las banderas de esquinas redondeadas para las tarjetas
ImDrawFlags GetCardCornerFlags(int cornerMode) {
    switch (cornerMode) {
        case 1: return ImDrawFlags_RoundCornersTop;
        case 2: return ImDrawFlags_RoundCornersBottom;
        case 3: return ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersBottomRight;
        default: return ImDrawFlags_RoundCornersAll;
    }
}

// Relleno de tarjeta con border-radius real y degradado vertical suave
void DrawRoundedCardFill(
    ImDrawList* draw,
    ImVec2 p1,
    ImVec2 p2,
    ImU32 topCol,
    ImU32 botCol,
    float rounding,
    ImDrawFlags cornerFlags
) {
    int vtxStart = draw->VtxBuffer.Size;
    draw->AddRectFilled(p1, p2, IM_COL32_WHITE, rounding, cornerFlags);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(
        draw,
        vtxStart,
        draw->VtxBuffer.Size,
        p1,
        ImVec2(p1.x, p2.y),
        topCol,
        botCol
    );
}

// Marco de vidrio con personalización en tiempo real
void DrawHtmlGlassFrame(
    ImDrawList* bgDraw,
    ImDrawList* winDraw,
    ImVec2 min,
    ImVec2 max,
    float rounding,
    float pulseT,
    ImVec4 glowCol = ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 1.0f),
    float glowIntensity = 1.0f,
    bool enableGlow = true,
    bool enableSheen = true,
    bool enableSpecular = true,
    bool enableBorder = true
) {
    if (enableGlow && glowIntensity > 0.01f) {
        int r = static_cast<int>(glowCol.x * 255.0f);
        int g = static_cast<int>(glowCol.y * 255.0f);
        int b = static_cast<int>(glowCol.z * 255.0f);
        float power = glowIntensity * (0.72f + 0.28f * pulseT);

        // Bloom exterior suave en 6 bandas solapadas (sin loops) para efecto resplandor real
        auto bloom = [&](float expand, float thickness, float baseAlpha) {
            int a = std::clamp(static_cast<int>(baseAlpha * power), 0, 255);
            if (a > 0) {
                bgDraw->AddRect(
                    min - ImVec2(expand, expand),
                    max + ImVec2(expand, expand),
                    IM_COL32(r, g, b, a),
                    rounding + expand * 0.65f,
                    0,
                    thickness
                );
            }
        };

        bloom(22.0f, 18.0f, 6.0f);
        bloom(15.0f, 14.0f, 12.0f);
        bloom(10.0f, 10.0f, 22.0f);
        bloom(6.0f,  7.0f,  36.0f);
        bloom(3.0f,  4.5f,  58.0f);
        bloom(1.0f,  2.5f,  95.0f);
    }

    if (enableSheen) {
        winDraw->PushClipRect(min, max, true);
        winDraw->AddRectFilledMultiColor(
            min, max,
            IM_COL32(255, 255, 255, 22),
            IM_COL32(255, 255, 255, 4),
            IM_COL32(180, 210, 255, 8),
            IM_COL32(255, 255, 255, 12)
        );
        winDraw->PopClipRect();
    }

    if (enableBorder) {
        winDraw->AddRect(min, max, kColStroke, rounding, 0, 1.0f);
    }
    if (enableSpecular) {
        float w = max.x - min.x;
        winDraw->AddLine(ImVec2(min.x + w * 0.12f, min.y + 1.0f), ImVec2(max.x - w * 0.12f, min.y + 1.0f), IM_COL32(255, 255, 255, 145), 1.0f);
    }
}

// Toggle con animación
bool HtmlRowSwitch(const char* label, bool* v, float dt, bool smooth) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;

    const ImGuiID id = window->GetID(label);
    const float rowW = ImGui::GetContentRegionAvail().x;
    const float rowH = 28.0f;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect totalBb(pos, ImVec2(pos.x + rowW, pos.y + rowH));

    ImGui::ItemSize(totalBb);
    if (!ImGui::ItemAdd(totalBb, id)) return false;

    bool hovered = false, held = false;
    bool pressed = ImGui::ButtonBehavior(totalBb, id, &hovered, &held);
    if (pressed) {
        *v = !(*v);
        ImGui::MarkItemEdited(id);
    }

    static std::unordered_map<ImGuiID, float> animMap;
    float& t = animMap[id];
    if (animMap.size() > 256) animMap.clear();
    t = smooth ? SmoothStep(t, *v ? 1.0f : 0.0f, 16.0f, dt) : (*v ? 1.0f : 0.0f);

    ImDrawList* draw = window->DrawList;
    ImVec2 textSize = ImGui::CalcTextSize(label);
    ImU32 labelCol = hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(213, 220, 236, 255);
    draw->AddText(ImVec2(pos.x, pos.y + (rowH - textSize.y) * 0.5f), labelCol, label);

    const float swW = 42.0f;
    const float swH = 24.0f;
    ImVec2 swMin(pos.x + rowW - swW, pos.y + (rowH - swH) * 0.5f);
    ImVec2 swMax(swMin.x + swW, swMin.y + swH);

    // Fondo
    int bgR = static_cast<int>(255 - t * 55);
    int bgG = static_cast<int>(255 - t * 35);
    int bgB = 255;
    int bgA = static_cast<int>(36 + t * 195);
    draw->AddRectFilled(swMin, swMax, IM_COL32(bgR, bgG, bgB, bgA), swH * 0.5f);
    draw->AddRect(swMin, swMax, IM_COL32(255, 255, 255, static_cast<int>(50 + t * 120)), swH * 0.5f, 0, 1.0f);

    // Perilla
    float knobX = swMin.x + 12.0f + t * 18.0f;
    float knobY = swMin.y + swH * 0.5f;
    int kR = static_cast<int>(240 - t * 200);
    int kG = static_cast<int>(244 - t * 190);
    int kB = static_cast<int>(255 - t * 190);
    draw->AddCircleFilled(ImVec2(knobX, knobY), 9.0f, IM_COL32(kR, kG, kB, 255), 24);

    return pressed;
}

// Combo estilizado (Select)
bool HtmlRowCombo(const char* label, const char* id, int* current, const char* const items[], int count) {
    float rowW = ImGui::GetContentRegionAvail().x;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(213, 220, 236, 255), "%s", label);
    ImGui::SameLine(rowW - 110.0f);
    ImGui::SetNextItemWidth(110.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1,1,1,0.04f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(1,1,1,0.08f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(1,1,1,0.12f));
    bool res = ImGui::Combo(id, current, items, count);
    ImGui::PopStyleColor(3);
    return res;
}

// Slider con valor dinámico a la derecha
bool HtmlSliderFloat(const char* label, float* v, float v_min, float v_max, const char* format, float width = -1.0f) {
    ImGui::PushID(label);
    char buf[64];
    snprintf(buf, sizeof(buf), format, *v);

    ImGui::TextColored(ImColor(102, 113, 138, 255), "%s", label);
    float textW = ImGui::CalcTextSize(buf).x;
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - textW + ImGui::GetCursorPosX());
    ImGui::TextColored(ImColor(122, 162, 255, 255), "%s", buf);

    ImGui::SetNextItemWidth(width < 0 ? -1.0f : width);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0.47f, 0.63f, 1.0f, 1.0f));
    bool res = ImGui::SliderFloat("##slider", v, v_min, v_max, "");
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return res;
}

// Keybind visual
void HtmlKeybind(const char* keyName, bool active = false) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 ts = ImGui::CalcTextSize(keyName);
    float w = std::max(44.0f, ts.x + 12.0f);
    float h = 22.0f;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImU32 bg = active ? IM_COL32(92, 240, 216, 40) : IM_COL32(255, 255, 255, 15);
    ImU32 border = active ? IM_COL32(92, 240, 216, 128) : kColStroke;
    ImU32 txt = active ? IM_COL32(92, 240, 216, 255) : IM_COL32(242, 245, 251, 255);

    draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bg, 5.0f);
    draw->AddRect(p, ImVec2(p.x + w, p.y + h), border, 5.0f, 0, 1.0f);
    draw->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), txt, keyName);

    ImGui::Dummy(ImVec2(w, h));
}

// Anillo de progreso
void DrawHtmlProgressRing(float progress, float thickness, const char* label = "Cargando...") {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;

    const float clamped = std::clamp(progress, 0.0f, 1.0f);
    ImVec2 regionSize(220.0f, 220.0f);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::SetCursorPos(ImGui::GetCursorPos() + ImVec2(
        std::max(0.0f, (avail.x - regionSize.x) * 0.5f),
        std::max(0.0f, (avail.y - regionSize.y) * 0.5f)
    ));

    ImGui::InvisibleButton("circle_area", regionSize);
    ImVec2 winPos = ImGui::GetItemRectMin();
    float radius = 95.0f;
    ImVec2 center(winPos.x + regionSize.x * 0.5f, winPos.y + regionSize.y * 0.5f);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddCircle(center, radius, IM_COL32(255, 255, 255, 18), 64, thickness);

    if (clamped > 0.001f) {
        const float start = -IM_PI * 0.5f;
        const float end = start + (2.0f * IM_PI) * clamped;
        draw->PathClear();
        draw->PathArcTo(center, radius, start, end, 64);
        draw->PathStroke(IM_COL32(138, 180, 255, 70), false, thickness + 5.0f);

        draw->PathClear();
        draw->PathArcTo(center, radius, start, end, 64);
        draw->PathStroke(IM_COL32(138, 180, 255, 245), false, thickness);
    }

    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(clamped * 100.0f));
    ImVec2 textSize = ImGui::CalcTextSize(label);
    ImVec2 pctSize = ImGui::CalcTextSize(pctBuf);
    draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y - 2.0f), kColText, label);
    draw->AddText(ImVec2(center.x - pctSize.x * 0.5f, center.y + 4.0f), kColTextMute, pctBuf);
}

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount                        = 2;
    sd.BufferDesc.Format                  = DXGI_FORMAT_B8G8R8A8_UNORM;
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

    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hWnd, &margins);
    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)        { g_pd3dDevice->Release();        g_pd3dDevice = nullptr; }
}

void SetupHtmlGlassStyle(float scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style.Alpha = 1.0f;
    style.WindowPadding = ImVec2(16.0f, 16.0f);
    style.WindowRounding = 28.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildRounding = 18.0f;
    style.ChildBorderSize = 0.0f;
    style.PopupRounding = 12.0f;
    style.PopupBorderSize = 1.0f;
    style.FramePadding = ImVec2(14.0f, 8.0f);
    style.FrameRounding = 12.0f;
    style.FrameBorderSize = 1.0f;
    style.ItemSpacing = ImVec2(10.0f, 10.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.GrabMinSize = 14.0f;
    style.GrabRounding = 10.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]             = ImVec4(0.95f, 0.96f, 0.98f, 1.00f);
    c[ImGuiCol_TextDisabled]     = ImVec4(0.40f, 0.44f, 0.54f, 1.00f);
    c[ImGuiCol_WindowBg]         = ImVec4(0.06f, 0.08f, 0.12f, 0.62f);
    c[ImGuiCol_ChildBg]          = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg]          = ImVec4(0.06f, 0.08f, 0.12f, 0.94f);
    c[ImGuiCol_Border]           = ImVec4(1.00f, 1.00f, 1.00f, 0.10f);
    c[ImGuiCol_FrameBg]          = ImVec4(1.00f, 1.00f, 1.00f, 0.04f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(1.00f, 1.00f, 1.00f, 0.07f);
    c[ImGuiCol_FrameBgActive]    = ImVec4(0.54f, 0.71f, 1.00f, 0.10f);
    c[ImGuiCol_Button]           = ImVec4(1.00f, 1.00f, 1.00f, 0.06f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(1.00f, 1.00f, 1.00f, 0.12f);
    c[ImGuiCol_ButtonActive]     = ImVec4(1.00f, 1.00f, 1.00f, 0.18f);
    c[ImGuiCol_Header]           = ImVec4(0.54f, 0.71f, 1.00f, 0.16f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.54f, 0.71f, 1.00f, 0.24f);
    c[ImGuiCol_HeaderActive]     = ImVec4(0.54f, 0.71f, 1.00f, 0.32f);
    c[ImGuiCol_SliderGrab]       = ImVec4(0.72f, 0.80f, 0.96f, 0.95f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
    c[ImGuiCol_Separator]        = ImVec4(1.00f, 1.00f, 1.00f, 0.12f);

    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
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
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
    wc.lpszClassName = L"LiquidGlassProClass";
    RegisterClassExW(&wc);

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED,
        wc.lpszClassName,
        L"Liquid Glass Panel - Pro",
        WS_POPUP,
        0, 0, screenW, screenH,
        nullptr, nullptr, wc.hInstance, nullptr
    );
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    SetupHtmlGlassStyle(mainScale);

    const char* segoePath = "C:\\Windows\\Fonts\\segoeui.ttf";
    FILE* fontFile = nullptr;
    ImFont* fontRegular = nullptr;
    ImFont* fontTitle = nullptr;
    if (fopen_s(&fontFile, segoePath, "rb") == 0 && fontFile) {
        fclose(fontFile);
        fontRegular = io.Fonts->AddFontFromFileTTF(segoePath, 16.0f * mainScale);
        fontTitle   = io.Fonts->AddFontFromFileTTF(segoePath, 20.0f * mainScale);
    } else {
        fontRegular = io.Fonts->AddFontDefault();
        fontTitle   = fontRegular;
    }

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    HANDLE frameTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    constexpr auto kFrameDuration = std::chrono::microseconds(8333);

    enum class AppScreen { Login, Register, Loading, MainPanel };
    AppScreen screen = AppScreen::Login;
    char username[128] = "Admin";
    char password[128] = "";
    char licenseKey[128] = "";
    float loadProgress = 0.0f;
    bool showPanel = true;

    int page = 0;
    int activeTab = 0;
    float tabAlpha = 1.0f;

    // Opciones ESP
    bool espBox = true;
    bool espName = true;
    bool espHealth = true;
    bool espSkeleton = true;
    bool espDistance = true;
    bool espRadar = true;
    bool espRadarZoom = true;
    bool espDirection = true;

    // Opciones Aimbot
    bool aimEnable = true;
    bool aimVisible = true;
    int aimHitbox = 0;
    const char* aimHitboxes[] = { "Head", "Neck", "Chest", "Nearest" };
    float aimSmooth = 72.0f;
    float aimFov = 120.0f;
    float aimDist = 450.0f;

    // Opciones Misc
    bool miscBhop = true;
    bool miscStrafe = true;
    bool miscNoFlash = true;
    bool miscNoRecoil = true;

    // Opciones Settings (personalización completa en tiempo real)
    int    setTheme         = 0;
    ImVec4 setAccentColor   = ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 1.0f);
    ImVec4 setBodyColor     = ImVec4(16.f / 255.f, 20.f / 255.f, 30.f / 255.f, 1.0f);
    ImVec4 setSidebarColor  = ImVec4(8.f / 255.f, 12.f / 255.f, 20.f / 255.f, 1.0f);
    ImVec4 setCardColor     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 setTextColor     = ImVec4(242.f / 255.f, 245.f / 255.f, 251.f / 255.f, 1.0f);
    float  setBodyOpacity   = 0.70f;
    float  setSideOpacity   = 0.84f;
    float  setCardOpacity   = 0.05f;
    float  setRounding      = 28.0f;
    float  setCardRounding  = 18.0f;
    int    setCardCorners   = 0;
    float  setGlowIntensity = 1.00f;
    float  setPulseSpeed    = 1.40f;
    float  setFontScale     = 1.00f;
    bool   setEnableGlow    = true;
    bool   setPulseGlow     = true;
    bool   setSheen         = true;
    bool   setSpecularLine  = true;
    bool   setHardBorder    = true;
    bool   setSmoothTabs    = true;
    bool   setLogoLine      = true;

    bool prevInsert = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    bool prevDelete = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
    bool prevEnd    = (GetAsyncKeyState(VK_END) & 0x8000) != 0;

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
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }

        const bool curInsert = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
        if (curInsert && !prevInsert) {
            showPanel = !showPanel;
            ToggleClickability(hwnd, showPanel);
        }
        prevInsert = curInsert;

        const bool curDelete = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
        const bool curEnd    = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
        if ((curDelete && !prevDelete) || (curEnd && !prevEnd)) {
            running = false;
        }
        prevDelete = curDelete;
        prevEnd    = curEnd;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // Aplicar personalización en tiempo real
        ImGuiStyle& style = ImGui::GetStyle();
        style.FontScaleDpi = mainScale * setFontScale;
        style.WindowRounding = setRounding;
        style.ChildRounding = setCardRounding;
        style.Colors[ImGuiCol_Text] = setTextColor;
        style.Colors[ImGuiCol_SliderGrab] = setAccentColor;
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(std::min(1.0f, setAccentColor.x + 0.15f), std::min(1.0f, setAccentColor.y + 0.15f), std::min(1.0f, setAccentColor.z + 0.15f), 1.0f);

        const float timeSec = static_cast<float>(ImGui::GetTime());
        const float pulseT = setPulseGlow ? (0.5f + 0.5f * sinf(timeSec * setPulseSpeed)) : 0.75f;
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        const float panelRounding = setRounding;
        const float cardRounding  = setCardRounding;

        if (showPanel) {
            if (screen == AppScreen::Login || screen == AppScreen::Register) {
                ImGui::SetNextWindowPos(center, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(440 * mainScale, 380 * mainScale), ImGuiCond_Always);
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(16.f / 255.f, 20.f / 255.f, 30.f / 255.f, 0.68f));
                if (ImGui::Begin("##AuthWindow", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    ImVec2 winPos = ImGui::GetWindowPos();
                    ImVec2 winSize = ImGui::GetWindowSize();
                    DrawHtmlGlassFrame(ImGui::GetBackgroundDrawList(), ImGui::GetWindowDrawList(), winPos, winPos + winSize, panelRounding, pulseT);

                    ImGui::SetCursorPos(ImVec2(winSize.x - 44.0f * mainScale, 18.0f * mainScale));
                    if (ImGui::SmallButton("X")) running = false;

                    ImGui::SetCursorPosY(24.0f * mainScale);
                    ImGui::PushFont(fontTitle);
                    const char* title = (screen == AppScreen::Login) ? "INICIAR SESION" : "CREAR CUENTA";
                    ImGui::SetCursorPosX((winSize.x - ImGui::CalcTextSize(title).x) * 0.5f);
                    ImGui::TextUnformatted(title);
                    ImGui::PopFont();

                    const char* sub = (screen == AppScreen::Login) ? "Acceso Liquid Glass" : "Registro de cuenta";
                    ImGui::SetCursorPosX((winSize.x - ImGui::CalcTextSize(sub).x) * 0.5f);
                    ImGui::TextDisabled("%s", sub);
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();

                    ImGui::SetCursorPosX(34.0f * mainScale);
                    ImGui::BeginChild("auth_card", ImVec2(winSize.x - 68.0f * mainScale, winSize.y - 125.0f * mainScale), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                    {
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::InputTextWithHint("##user", "Usuario", username, sizeof(username));
                        ImGui::Spacing();

                        ImGui::SetNextItemWidth(-1.0f);
                        bool enter = ImGui::InputTextWithHint("##pass", "Contrasena", password, sizeof(password), ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);

                        if (screen == AppScreen::Login) {
                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 0.22f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 0.34f));
                            if (ImGui::Button("Entrar al Panel", ImVec2(-1.0f, 38.0f * mainScale)) || enter) {
                                loadProgress = 0.0f;
                                screen = AppScreen::Loading;
                            }
                            ImGui::PopStyleColor(2);
                            ImGui::Spacing();
                            if (ImGui::Button("Crear cuenta nueva", ImVec2(-1.0f, 34.0f * mainScale))) {
                                screen = AppScreen::Register;
                            }
                        } else {
                            ImGui::Spacing();
                            ImGui::SetNextItemWidth(-1.0f);
                            bool regEnter = ImGui::InputTextWithHint("##key", "Clave de licencia", licenseKey, sizeof(licenseKey), ImGuiInputTextFlags_EnterReturnsTrue);
                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 0.22f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(138.f / 255.f, 180.f / 255.f, 255.f / 255.f, 0.34f));
                            if (ImGui::Button("Registrar", ImVec2(-1.0f, 38.0f * mainScale)) || regEnter) {
                                screen = AppScreen::Login;
                            }
                            ImGui::PopStyleColor(2);
                            ImGui::Spacing();
                            if (ImGui::Button("Volver a Iniciar Sesion", ImVec2(-1.0f, 34.0f * mainScale))) {
                                screen = AppScreen::Login;
                            }
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::End();
                ImGui::PopStyleColor();
            } else if (screen == AppScreen::Loading) {
                ImGui::SetNextWindowPos(center, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(440 * mainScale, 380 * mainScale), ImGuiCond_Always);
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(16.f / 255.f, 20.f / 255.f, 30.f / 255.f, 0.68f));
                if (ImGui::Begin("##LoadingWindow", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    ImVec2 winPos = ImGui::GetWindowPos();
                    ImVec2 winSize = ImGui::GetWindowSize();
                    DrawHtmlGlassFrame(ImGui::GetBackgroundDrawList(), ImGui::GetWindowDrawList(), winPos, winPos + winSize, panelRounding, pulseT);

                    DrawHtmlProgressRing(loadProgress, 7.0f * mainScale, "Cargando modulos...");
                    loadProgress += 0.90f * io.DeltaTime;
                    if (loadProgress >= 1.0f) {
                        screen = AppScreen::MainPanel;
                    }
                }
                ImGui::End();
                ImGui::PopStyleColor();
            } else if (screen == AppScreen::MainPanel) {
                // Ventana principal agrandada para albergar los paneles
                ImGui::SetNextWindowPos(center, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(1200 * mainScale, 700 * mainScale), ImGuiCond_Always);
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
                if (ImGui::Begin("##MainPanel", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
                    ImVec2 pos = ImGui::GetWindowPos();
                    ImVec2 size = ImGui::GetWindowSize();
                    const float splitX = 200.0f * mainScale;
                    const float headerH = 56.0f * mainScale;

                    // Fondos Sidebar y Contenido
                    ImU32 sideColU32 = ImGui::GetColorU32(ImVec4(setSidebarColor.x, setSidebarColor.y, setSidebarColor.z, setSideOpacity));
                    ImU32 bodyColU32 = ImGui::GetColorU32(ImVec4(setBodyColor.x, setBodyColor.y, setBodyColor.z, setBodyOpacity));
                    draw->AddRectFilled(pos, ImVec2(pos.x + splitX, pos.y + size.y), sideColU32, panelRounding, ImDrawFlags_RoundCornersLeft);
                    draw->AddRectFilled(ImVec2(pos.x + splitX, pos.y), pos + size, bodyColU32, panelRounding, ImDrawFlags_RoundCornersRight);
                    DrawHtmlGlassFrame(bgDraw, draw, pos, pos + size, panelRounding, pulseT, setAccentColor, setGlowIntensity, setEnableGlow, setSheen, setSpecularLine, setHardBorder);

                    // Divisores
                    draw->AddLine(ImVec2(pos.x + splitX, pos.y + 16.f), ImVec2(pos.x + splitX, pos.y + size.y - 16.f), kColStroke, 1.0f);
                    draw->AddLine(ImVec2(pos.x + splitX + 26.f, pos.y + headerH), ImVec2(pos.x + size.x - 26.f, pos.y + headerH), kColStroke, 1.0f);

                    // Brand
                    const char* brand = "LIQUID UI";
                    ImVec2 brandSize = ImGui::CalcTextSize(brand);
                    draw->AddText(ImVec2(pos.x + (splitX - brandSize.x) * 0.5f, pos.y + 22.0f * mainScale), ImGui::GetColorU32(setTextColor), brand);
                    if (setLogoLine) {
                        draw->AddLine(ImVec2(pos.x + splitX * 0.22f, pos.y + 50.f * mainScale), ImVec2(pos.x + splitX * 0.78f, pos.y + 50.f * mainScale), ImGui::GetColorU32(setAccentColor), 1.5f);
                    }

                    // Headers Dinámicos
                    const char* sectionNames[] = { "Aimbot", "Visuals", "ESP", "Misc", "Configs", "Settings" };
                    const char* subNames[] = { "Aim · Target · Smooth", "ESP · Radar · Crosshair", "Overlay · Skeleton · Filter", "Movement · Utility · Exploits", "Perfiles · Import · Export", "Appearance · System · Security" };

                    draw->AddText(ImVec2(pos.x + splitX + 26.f, pos.y + 20.f * mainScale), kColText, sectionNames[activeTab]);
                    draw->AddText(ImVec2(pos.x + splitX + 26.f + ImGui::CalcTextSize(sectionNames[activeTab]).x + 12.f, pos.y + 22.f * mainScale), kColTextMute, subNames[activeTab]);

                    // Status FPS
                    char statusRight[96];
                    std::snprintf(statusRight, sizeof(statusRight), "%.0f FPS  ·  INJECTED", io.Framerate);
                    float statusW = ImGui::CalcTextSize(statusRight).x;
                    draw->AddText(ImVec2(pos.x + size.x - statusW - 120.f * mainScale, pos.y + 21.f * mainScale), kColTextMute, statusRight);

                    // Botones Minimizar/Cerrar
                    ImGui::SetCursorPos(ImVec2(size.x - 90.0f * mainScale, 14.0f * mainScale));
                    if (ImGui::Button("-", ImVec2(30.0f * mainScale, 28.0f * mainScale))) ShowWindow(hwnd, SW_MINIMIZE);
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 107.f / 255.f, 122.f / 255.f, 0.22f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 107.f / 255.f, 122.f / 255.f, 0.42f));
                    if (ImGui::Button("X", ImVec2(30.0f * mainScale, 28.0f * mainScale))) running = false;
                    ImGui::PopStyleColor(2);

                    if (!setSmoothTabs) {
                        activeTab = page;
                        tabAlpha = 1.0f;
                    } else if (page == activeTab) {
                        tabAlpha = SmoothStep(tabAlpha, 1.0f, 18.0f, io.DeltaTime);
                    } else {
                        tabAlpha = SmoothStep(tabAlpha, 0.0f, 18.0f, io.DeltaTime);
                        if (tabAlpha < 0.02f) activeTab = page;
                    }

                    // Sidebar Tabs
                    const char* tabLabels[] = { "Aimbot", "Visuals", "ESP", "Misc", "Configs", "Settings" };
                    const char* tabIcons[] = { "◎", "◈", "▣", "✧", "▤", "⚙" };
                    const float tabX = pos.x + 14.0f * mainScale;
                    const float tabW = splitX - 28.0f * mainScale;
                    const float tabH = 38.0f * mainScale;

                    for (int i = 0; i < 6; ++i) {
                        float tabY = pos.y + 72.0f * mainScale + i * 46.0f * mainScale;
                        ImGui::SetCursorPos(ImVec2(14.0f * mainScale, 72.0f * mainScale + i * 46.0f * mainScale));
                        ImGui::PushID(i);
                        if (ImGui::InvisibleButton("##htab", ImVec2(tabW, tabH))) page = i;
                        bool hov = ImGui::IsItemHovered();
                        bool act = (page == i);

                        if (act) {
                            draw->AddRectFilledMultiColor(
                                ImVec2(tabX, tabY), ImVec2(tabX + tabW, tabY + tabH),
                                IM_COL32(255, 255, 255, 33), IM_COL32(255, 255, 255, 33),
                                IM_COL32(255, 255, 255, 13), IM_COL32(255, 255, 255, 13)
                            );
                            draw->AddRect(ImVec2(tabX, tabY), ImVec2(tabX + tabW, tabY + tabH), kColStrokeHi, 10.0f, 0, 1.0f);
                            draw->AddRectFilled(ImVec2(tabX, tabY + 7.0f), ImVec2(tabX + 3.0f, tabY + tabH - 7.0f), IM_COL32(255, 255, 255, 240), 2.0f);
                        } else if (hov) {
                            draw->AddRectFilled(ImVec2(tabX, tabY), ImVec2(tabX + tabW, tabY + tabH), IM_COL32(255, 255, 255, 13), 10.0f);
                        }

                        // Icono y Texto
                        draw->AddText(ImVec2(tabX + 12.0f, tabY + (tabH - ImGui::CalcTextSize(tabIcons[i]).y) * 0.5f), act ? IM_COL32(255,255,255,255) : kColTextMute, tabIcons[i]);
                        draw->AddText(ImVec2(tabX + 34.0f, tabY + (tabH - ImGui::CalcTextSize(tabLabels[i]).y) * 0.5f), act ? IM_COL32(255,255,255,255) : (hov ? kColTextDim : kColTextMute), tabLabels[i]);
                        ImGui::PopID();
                    }

                    // User Badge
                    draw->AddLine(ImVec2(pos.x + 14.f, pos.y + size.y - 52.f), ImVec2(pos.x + splitX - 14.f, pos.y + size.y - 52.f), kColStroke, 1.0f);
                    draw->AddCircleFilled(ImVec2(pos.x + 26.f, pos.y + size.y - 26.f), 3.5f, IM_COL32(92, 240, 154, 255));
                    draw->AddText(ImVec2(pos.x + 36.f, pos.y + size.y - 32.f), kColText, "Admin");
                    draw->AddRectFilled(ImVec2(pos.x + splitX - 46.f, pos.y + size.y - 34.f), ImVec2(pos.x + splitX - 16.f, pos.y + size.y - 18.f), IM_COL32(92, 240, 216, 30), 4.0f);
                    draw->AddRect(ImVec2(pos.x + splitX - 46.f, pos.y + size.y - 34.f), ImVec2(pos.x + splitX - 16.f, pos.y + size.y - 18.f), IM_COL32(92, 240, 216, 80), 4.0f);
                    draw->AddText(ImVec2(pos.x + splitX - 41.f, pos.y + size.y - 31.f), IM_COL32(92, 240, 216, 255), "PRO");

                    // Funciones de dibujo de Cartas
                    auto DrawCard = [&](const char* title, ImVec2 boxPos, ImVec2 boxSize, const char* badge = nullptr) {
                        ImVec2 p1 = pos + boxPos;
                        ImVec2 p2 = p1 + boxSize;
                        bool hov = ImGui::IsMouseHoveringRect(p1, p2, false);
                        ImDrawFlags cFlags = GetCardCornerFlags(setCardCorners);

                        ImU32 topCol = ImGui::GetColorU32(ImVec4(setCardColor.x, setCardColor.y, setCardColor.z, setCardOpacity));
                        ImU32 botCol = ImGui::GetColorU32(ImVec4(setCardColor.x, setCardColor.y, setCardColor.z, setCardOpacity * 0.35f));
                        DrawRoundedCardFill(draw, p1, p2, topCol, botCol, cardRounding, cFlags);

                        if (setHardBorder) {
                            draw->AddRect(p1, p2, hov ? IM_COL32(255, 255, 255, 46) : kColStroke, cardRounding, cFlags, 1.0f);
                        }
                        ImDrawFlags headFlags = (cFlags & ImDrawFlags_RoundCornersTop) ? (cFlags & ImDrawFlags_RoundCornersTop) : ImDrawFlags_RoundCornersNone;
                        draw->AddRectFilled(p1, ImVec2(p2.x, p1.y + 40.f * mainScale), IM_COL32(255, 255, 255, 8), cardRounding, headFlags);
                        draw->AddLine(ImVec2(p1.x + 16.f, p1.y + 1.f), ImVec2(p2.x - 16.f, p1.y + 1.f), IM_COL32(255, 255, 255, 90), 1.0f);
                        draw->AddLine(ImVec2(p1.x, p1.y + 40.f * mainScale), ImVec2(p2.x, p1.y + 40.f * mainScale), kColStroke, 1.0f);

                        draw->AddText(ImVec2(p1.x + 16.f, p1.y + 12.f * mainScale), IM_COL32(205, 214, 234, 255), title);

                        if (badge) {
                            float titleW = ImGui::CalcTextSize(title).x;
                            ImVec2 bp(p1.x + 16.f + titleW + 8.f, p1.y + 10.f * mainScale);
                            ImVec2 bsize(ImGui::CalcTextSize(badge).x + 10.f, 18.f);
                            draw->AddRectFilled(bp, ImVec2(bp.x + bsize.x, bp.y + bsize.y), IM_COL32(122, 162, 255, 40), 4.0f);
                            draw->AddRect(bp, ImVec2(bp.x + bsize.x, bp.y + bsize.y), IM_COL32(122, 162, 255, 80), 4.0f);
                            draw->AddText(ImVec2(bp.x + 5.f, bp.y + 2.f), IM_COL32(122, 162, 255, 255), badge);
                        }
                    };

                    auto BeginCard = [&](const char* title, const char* id, ImVec2 boxPos, ImVec2 boxSize, const char* badge = nullptr) {
                        DrawCard(title, boxPos, boxSize, badge);
                        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
                        ImGui::SetCursorPos(ImVec2(boxPos.x + 16.f, boxPos.y + 52.f * mainScale));
                        ImGui::BeginChild(id, ImVec2(boxSize.x - 32.f, boxSize.y - 64.f * mainScale), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
                    };

                    auto EndCard = [&]() {
                        ImGui::EndChild();
                        ImGui::PopStyleColor();
                    };

                    const float contentX = splitX + 26.f * mainScale;
                    const float colGap = 14.f * mainScale;
                    const float colW = (size.x - contentX - 26.f * mainScale - colGap) * 0.5f;
                    const float col2X = contentX + colW + colGap;

                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, tabAlpha);
                    {
                        // ---------------- PANEL AIMBOT ----------------
                        if (activeTab == 0) {
                            BeginCard("OBJETIVO", "panel_aim_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW, 310 * mainScale), "CORE");
                            {
                                HtmlRowSwitch("Enable Aimbot", &aimEnable, io.DeltaTime, true);
                                ImGui::AlignTextToFramePadding();
                                ImGui::TextColored(ImColor(213, 220, 236, 255), "Aim Key");
                                ImGui::SameLine(ImGui::GetContentRegionAvail().x - 50.f);
                                HtmlKeybind("MOUSE2");
                                HtmlRowCombo("Hitbox", "##hitbox", &aimHitbox, aimHitboxes, IM_ARRAYSIZE(aimHitboxes));
                                HtmlRowSwitch("Visible Check", &aimVisible, io.DeltaTime, true);
                            }
                            EndCard();

                            BeginCard("SMOOTHING", "panel_aim_2", ImVec2(col2X, 76 * mainScale), ImVec2(colW, 310 * mainScale), "HUMAN");
                            {
                                HtmlSliderFloat("Smooth Factor", &aimSmooth, 0.f, 100.f, "%.2f");
                                ImGui::Spacing();
                                HtmlSliderFloat("FOV Radius", &aimFov, 0.f, 360.f, "%.0f°");
                                ImGui::Spacing();
                                HtmlSliderFloat("Max Distance", &aimDist, 0.f, 1000.f, "%.0f m");
                            }
                            EndCard();
                        }
                        // ---------------- PANEL VISUALS ----------------
                        else if (activeTab == 1) {
                            BeginCard("PLAYER ESP", "panel_vis_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW, 310 * mainScale));
                            {
                                HtmlRowSwitch("Box ESP", &espBox, io.DeltaTime, true);
                                HtmlRowSwitch("Skeleton", &espSkeleton, io.DeltaTime, true);
                                HtmlRowSwitch("Name Tags", &espName, io.DeltaTime, true);
                                HtmlRowSwitch("Health Bar", &espHealth, io.DeltaTime, true);
                                HtmlRowSwitch("Distance", &espDistance, io.DeltaTime, true);
                            }
                            EndCard();

                            BeginCard("WORLD & RADAR", "panel_vis_2", ImVec2(col2X, 76 * mainScale), ImVec2(colW, 310 * mainScale));
                            {
                                HtmlRowSwitch("Radar 2D", &espRadar, io.DeltaTime, true);
                                HtmlRowSwitch("Radar Zoom", &espRadarZoom, io.DeltaTime, true);
                                HtmlRowSwitch("Enemy Direction", &espDirection, io.DeltaTime, true);
                                ImGui::Spacing();
                                ImGui::Separator();
                                ImGui::Spacing();
                                ImGui::TextColored(ImColor(102, 113, 138, 255), "Color ESP");
                                ImGui::SameLine(ImGui::GetContentRegionAvail().x - 40.f);
                                static ImVec4 espColor = ImVec4(1.0f, 0.42f, 0.48f, 1.0f);
                                ImGui::ColorEdit4("##espCol", (float*)&espColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar);
                            }
                            EndCard();
                        }
                        // ---------------- PANEL ESP ----------------
                        else if (activeTab == 2) {
                            BeginCard("OVERLAY FILTER", "panel_esp_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW, 230 * mainScale));
                            {
                                bool temp1 = true, temp2 = true, temp3 = false;
                                HtmlRowSwitch("Team Check", &temp1, io.DeltaTime, true);
                                HtmlRowSwitch("Ignore Dead", &temp2, io.DeltaTime, true);
                                HtmlRowSwitch("Only Visible", &temp3, io.DeltaTime, true);
                            }
                            EndCard();

                            BeginCard("PREVIEW", "panel_esp_2", ImVec2(contentX, 320 * mainScale), ImVec2(colW * 2.0f + colGap, 160 * mainScale), "LIVE");
                            {
                                // Simulación de barras
                                ImVec2 p = ImGui::GetCursorScreenPos();
                                float w = ImGui::GetContentRegionAvail().x;
                                float h = 40.0f;
                                float barW = (w - 30.f) / 16.f;
                                float heights[] = {0.6f, 0.8f, 0.45f, 0.9f, 0.7f, 0.55f, 0.75f, 0.95f, 0.65f, 0.4f, 0.85f, 0.6f, 0.7f, 0.5f, 0.88f, 0.72f};
                                for (int i = 0; i < 16; ++i) {
                                    float x = p.x + i * (barW + 2.f);
                                    float bh = heights[i] * h;
                                    draw->AddRectFilled(ImVec2(x, p.y + h - bh), ImVec2(x + barW, p.y + h), IM_COL32(122, 162, 255, 200), 2.0f);
                                }
                                ImGui::Dummy(ImVec2(w, h));
                            }
                            EndCard();
                        }
                        // ---------------- PANEL MISC ----------------
                        else if (activeTab == 3) {
                            BeginCard("MOVEMENT", "panel_misc_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW, 250 * mainScale));
                            {
                                HtmlRowSwitch("Bunny Hop", &miscBhop, io.DeltaTime, true);
                                HtmlRowSwitch("Auto Strafe", &miscStrafe, io.DeltaTime, true);
                                ImGui::Spacing();
                                float speed = 1.0f;
                                HtmlSliderFloat("Strafe Speed", &speed, 0.5f, 2.0f, "%.1fx");
                            }
                            EndCard();

                            BeginCard("UTILITY", "panel_misc_2", ImVec2(col2X, 76 * mainScale), ImVec2(colW, 250 * mainScale));
                            {
                                HtmlRowSwitch("No Flash", &miscNoFlash, io.DeltaTime, true);
                                HtmlRowSwitch("No Recoil", &miscNoRecoil, io.DeltaTime, true);
                                bool temp = false;
                                HtmlRowSwitch("No Smoke", &temp, io.DeltaTime, true);
                            }
                            EndCard();
                        }
                        // ---------------- PANEL CONFIGS ----------------
                        else if (activeTab == 4) {
                            BeginCard("PERFILES GUARDADOS", "panel_cfg_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW * 2.0f + colGap, 340 * mainScale), "LOCAL");
                            {
                                const char* files[] = {"competitive.cfg", "legit.cfg", "rage.cfg"};
                                const char* dates[] = {"Hace 2 horas", "Hace 5 días", "Hace 3 semanas"};

                                for (int i = 0; i < 3; ++i) {
                                    ImGui::PushID(i);
                                    ImVec2 p = ImGui::GetCursorScreenPos();
                                    float w = ImGui::GetContentRegionAvail().x;
                                    float h = 50.0f;

                                    draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 255, 255, 10), 8.0f);
                                    draw->AddRect(p, ImVec2(p.x + w, p.y + h), kColStroke, 8.0f);

                                    draw->AddText(ImVec2(p.x + 12.f, p.y + 8.f), IM_COL32(255,255,255,255), files[i]);
                                    draw->AddText(ImVec2(p.x + 12.f, p.y + 26.f), kColTextMute, dates[i]);

                                    ImGui::SetCursorScreenPos(ImVec2(p.x + w - 200.f, p.y + 10.f));
                                    if (ImGui::Button("Cargar", ImVec2(60, 28))) {}
                                    ImGui::SameLine();
                                    if (ImGui::Button("Borrar", ImVec2(60, 28))) {}

                                    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 8.f));
                                    ImGui::Dummy(ImVec2(0.0f, 0.0f));
                                    ImGui::PopID();
                                }
                            }
                            EndCard();
                        }
                        // ---------------- PANEL SETTINGS ----------------
                        else if (activeTab == 5) {
                            BeginCard("APPEARANCE & COLORS", "panel_set_1", ImVec2(contentX, 76 * mainScale), ImVec2(colW, 592 * mainScale), "LIVE");
                            {
                                const char* themes[] = {
                                    "Liquid Blue", "Pure White", "Cyber Violet",
                                    "Crimson Red", "Emerald", "Midnight", "Personalizado"
                                };
                                if (HtmlRowCombo("Tema Rapido", "##theme", &setTheme, themes, IM_ARRAYSIZE(themes))) {
                                    switch (setTheme) {
                                        case 0: // Liquid Blue
                                            setAccentColor  = ImVec4(138.f/255.f, 180.f/255.f, 255.f/255.f, 1.0f);
                                            setBodyColor    = ImVec4(16.f/255.f, 20.f/255.f, 30.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(8.f/255.f, 12.f/255.f, 20.f/255.f, 1.0f);
                                            setCardColor    = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
                                            setTextColor    = ImVec4(242.f/255.f, 245.f/255.f, 251.f/255.f, 1.0f);
                                            break;
                                        case 1: // Pure White
                                            setAccentColor  = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
                                            setBodyColor    = ImVec4(14.f/255.f, 16.f/255.f, 22.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(8.f/255.f, 9.f/255.f, 13.f/255.f, 1.0f);
                                            setCardColor    = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
                                            setTextColor    = ImVec4(0.96f, 0.97f, 0.99f, 1.0f);
                                            break;
                                        case 2: // Cyber Violet
                                            setAccentColor  = ImVec4(201.f/255.f, 140.f/255.f, 255.f/255.f, 1.0f);
                                            setBodyColor    = ImVec4(18.f/255.f, 14.f/255.f, 30.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(10.f/255.f, 8.f/255.f, 18.f/255.f, 1.0f);
                                            break;
                                        case 3: // Crimson Red
                                            setAccentColor  = ImVec4(1.0f, 95.f/255.f, 110.f/255.f, 1.0f);
                                            setBodyColor    = ImVec4(24.f/255.f, 12.f/255.f, 16.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(14.f/255.f, 7.f/255.f, 10.f/255.f, 1.0f);
                                            break;
                                        case 4: // Emerald
                                            setAccentColor  = ImVec4(80.f/255.f, 235.f/255.f, 160.f/255.f, 1.0f);
                                            setBodyColor    = ImVec4(10.f/255.f, 22.f/255.f, 18.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(6.f/255.f, 14.f/255.f, 12.f/255.f, 1.0f);
                                            break;
                                        case 5: // Midnight
                                            setAccentColor  = ImVec4(110.f/255.f, 145.f/255.f, 220.f/255.f, 1.0f);
                                            setBodyColor    = ImVec4(6.f/255.f, 8.f/255.f, 14.f/255.f, 1.0f);
                                            setSidebarColor = ImVec4(3.f/255.f, 4.f/255.f, 8.f/255.f, 1.0f);
                                            break;
                                        default: break;
                                    }
                                }

                                auto ColorRow = [&](const char* lbl, const char* cid, ImVec4& col) {
                                    float aw = ImGui::GetContentRegionAvail().x;
                                    ImGui::AlignTextToFramePadding();
                                    ImGui::TextColored(ImColor(213, 220, 236, 255), "%s", lbl);
                                    ImGui::SameLine(aw - 34.f * mainScale);
                                    if (ImGui::ColorEdit4(cid, (float*)&col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar)) {
                                        setTheme = 6;
                                    }
                                };

                                ColorRow("Color Acento / Glow", "##setAcc", setAccentColor);
                                ColorRow("Fondo Principal",     "##setBod", setBodyColor);
                                ColorRow("Fondo Sidebar",       "##setSid", setSidebarColor);
                                ColorRow("Color Tarjetas",      "##setCrd", setCardColor);
                                ColorRow("Color Texto",         "##setTxt", setTextColor);

                                ImGui::Separator();
                                HtmlSliderFloat("Opacidad Cuerpo",  &setBodyOpacity, 0.30f, 1.00f, "%.2f");
                                HtmlSliderFloat("Opacidad Sidebar", &setSideOpacity, 0.35f, 1.00f, "%.2f");
                                HtmlSliderFloat("Opacidad Tarjetas",&setCardOpacity, 0.01f, 0.25f, "%.2f");
                                HtmlSliderFloat("Escala Fuente",    &setFontScale,   0.85f, 1.25f, "%.2fx");

                                ImGui::Spacing();
                                if (ImGui::Button("Restablecer Defaults", ImVec2(-1.0f, 32.f * mainScale))) {
                                    setTheme         = 0;
                                    setAccentColor   = ImVec4(138.f/255.f, 180.f/255.f, 255.f/255.f, 1.0f);
                                    setBodyColor     = ImVec4(16.f/255.f, 20.f/255.f, 30.f/255.f, 1.0f);
                                    setSidebarColor  = ImVec4(8.f/255.f, 12.f/255.f, 20.f/255.f, 1.0f);
                                    setCardColor     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
                                    setTextColor     = ImVec4(242.f/255.f, 245.f/255.f, 251.f/255.f, 1.0f);
                                    setBodyOpacity   = 0.70f;
                                    setSideOpacity   = 0.84f;
                                    setCardOpacity   = 0.05f;
                                    setRounding      = 28.0f;
                                    setCardRounding  = 18.0f;
                                    setGlowIntensity = 1.00f;
                                    setPulseSpeed    = 1.40f;
                                    setFontScale     = 1.00f;
                                    setEnableGlow    = true;
                                    setPulseGlow     = true;
                                    setSheen         = true;
                                    setSpecularLine  = true;
                                    setHardBorder    = true;
                                    setSmoothTabs    = true;
                                    setLogoLine      = true;
                                }
                            }
                            EndCard();

                            BeginCard("GLOW, GEOMETRY & SYSTEM", "panel_set_2", ImVec2(col2X, 76 * mainScale), ImVec2(colW, 592 * mainScale), "PRO");
                            {
                                HtmlRowSwitch("Glow Exterior",           &setEnableGlow,   io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Pulso Dinamico",          &setPulseGlow,    io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Reflejo Cristal (Sheen)", &setSheen,        io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Linea Especular Top",     &setSpecularLine, io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Bordes Finos 1px",        &setHardBorder,   io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Transiciones Suaves",     &setSmoothTabs,   io.DeltaTime, setSmoothTabs);
                                HtmlRowSwitch("Linea Acento Logo",       &setLogoLine,     io.DeltaTime, setSmoothTabs);

                                ImGui::Separator();
                                HtmlSliderFloat("Intensidad Glow",   &setGlowIntensity, 0.0f, 2.5f, "%.2fx");
                                HtmlSliderFloat("Velocidad Pulso",   &setPulseSpeed,    0.2f, 5.0f, "%.1fx");
                                HtmlSliderFloat("Rounding Ventana",  &setRounding,      0.0f, 40.f, "%.0f px");
                                HtmlSliderFloat("Rounding Tarjetas", &setCardRounding,  0.0f, 30.f, "%.0f px");
                                const char* cornerModes[] = { "Todas", "Solo Arriba", "Solo Abajo", "Diagonal" };
                                HtmlRowCombo("Esquinas Tarjetas", "##cardCorners", &setCardCorners, cornerModes, IM_ARRAYSIZE(cornerModes));

                                ImGui::Separator();
                                ImGui::TextColored(ImColor(102, 113, 138, 255), "Estado:");
                                ImGui::SameLine(90.f * mainScale);
                                ImGui::TextColored(ImColor(92, 240, 154, 255), "Activo (%.0f FPS)", io.Framerate);

                                ImGui::Spacing();
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0.08f));
                                if (ImGui::Button("Cerrar Sesion", ImVec2(-1.0f, 32.f * mainScale))) {
                                    screen = AppScreen::Login;
                                }
                                ImGui::PopStyleColor();
                            }
                            EndCard();
                        }
                    }
                    ImGui::PopStyleVar();
                }
                ImGui::End();
                ImGui::PopStyleColor();
            }
        } else {
            const char* hintTxt = "Presiona INSERT para mostrar el panel";
            ImVec2 hs = ImGui::CalcTextSize(hintTxt);
            ImVec2 hp(center.x - hs.x * 0.5f - 18.0f, screenH - 54.0f * mainScale);
            ImDrawList* bg = ImGui::GetBackgroundDrawList();
            bg->AddRectFilled(hp, ImVec2(hp.x + hs.x + 36.0f, hp.y + 30.0f), IM_COL32(10, 14, 22, 180), 999.0f);
            bg->AddRect(hp, ImVec2(hp.x + hs.x + 36.0f, hp.y + 30.0f), kColStroke, 999.0f, 0, 1.0f);
            bg->AddText(ImVec2(hp.x + 18.0f, hp.y + 7.0f), kColTextMute, hintTxt);
        }

        ImGui::Render();
        const float clearColorWithAlpha[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clearColorWithAlpha);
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
