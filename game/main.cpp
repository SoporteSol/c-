#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "engine/audio/AudioEngine.h"
#include "engine/core/GraphicsConfig.h"
#include "engine/core/Input.h"
#include "engine/core/Log.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/renderer/Renderer.h"

#include "game/GameUI.h"
#include "game/PlayerSystem.h"
#include "game/TrafficSystem.h"
#include "game/WorldCity.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <algorithm>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

eng::Input* g_inputPtr = nullptr;
int         g_winW = 1280;
int         g_winH = 720;
bool        g_minimized = false;

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return TRUE;
    }

    switch (msg) {
        case WM_SIZE:
            g_minimized = (wParam == SIZE_MINIMIZED);
            if (!g_minimized) {
                g_winW = LOWORD(lParam);
                g_winH = HIWORD(lParam);
            }
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (g_inputPtr && wParam < 256) g_inputPtr->OnKeyDown(static_cast<uint8_t>(wParam));
            return 0;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (g_inputPtr && wParam < 256) g_inputPtr->OnKeyUp(static_cast<uint8_t>(wParam));
            return 0;
        case WM_LBUTTONDOWN:
            if (g_inputPtr) g_inputPtr->OnMouseButton(0, true);
            return 0;
        case WM_LBUTTONUP:
            if (g_inputPtr) g_inputPtr->OnMouseButton(0, false);
            return 0;
        case WM_RBUTTONDOWN:
            if (g_inputPtr) g_inputPtr->OnMouseButton(1, true);
            return 0;
        case WM_RBUTTONUP:
            if (g_inputPtr) g_inputPtr->OnMouseButton(1, false);
            return 0;
        case WM_MOUSEWHEEL:
            if (g_inputPtr) {
                g_inputPtr->OnMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / 120.0f);
            }
            return 0;
        case WM_KILLFOCUS:
            if (g_inputPtr) {
                g_inputPtr->Reset();
                g_inputPtr->SetCursorLocked(hwnd, false);
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    eng::Log::Init("assets/engine.log");

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_CLASSDC;
    wc.lpfnWndProc   = MainWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"ApexStudioEngineWnd";
    RegisterClassExW(&wc);

    RECT wr{0, 0, g_winW, g_winH};
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowW(
        wc.lpszClassName,
        L"SUNSET BAY - Apex Studio Engine (D3D11 PBR + Jolt Physics)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) {
        eng::Log::Error("Failed to create Win32 window.");
        return 1;
    }

    eng::Input input;
    g_inputPtr = &input;

    eng::GraphicsConfig cfg;
    bool hadSavedConfig = cfg.LoadFromFile("graphics_settings.ini");

    eng::Renderer renderer;
    if (!renderer.Init(hwnd, g_winW, g_winH, cfg)) {
        eng::Log::Error("Renderer Init failed.");
        return 1;
    }
    if (!hadSavedConfig) {
        cfg.AutoSelectForAdapter(renderer.Device().AdapterName());
        cfg.SaveToFile("graphics_settings.ini");
    }

    // ImGui Init
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(renderer.Device().Dev(), renderer.Device().Ctx());

    eng::PhysicsWorld physics;
    if (!physics.Init()) {
        eng::Log::Error("PhysicsWorld Init failed.");
        return 1;
    }

    eng::AudioEngine audio;
    audio.Init();

    game::AssetLibrary assets;
    assets.LoadAll(renderer);

    game::WorldCity world;
    world.Build(renderer, physics, assets);

    game::TrafficSystem traffic;
    traffic.SpawnAll(physics, assets);

    game::PlayerSystem player;
    player.Init(physics, {-3.0f, 0.35f, 34.0f});

    physics.OptimizeBroadPhase();

    game::GameUI ui;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    LARGE_INTEGER freq{}, lastT{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&lastT);

    bool  menuOpen     = false;
    bool  showProfiler = false;
    float totalTimeSec = 0.0f;
    float fpsSmooth    = 60.0f;
    float msSmooth     = 16.6f;
    int   playerMoney  = 25000;
    uint64_t frameCount = 0;

    std::vector<eng::CollisionImpact> impacts;

    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (g_minimized) {
            Sleep(30);
            QueryPerformanceCounter(&lastT);
            continue;
        }

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - lastT.QuadPart) / static_cast<float>(freq.QuadPart);
        lastT = now;
        dt = eng::Clamp(dt, 0.0001f, 0.05f);
        totalTimeSec += dt;
        float instFps = 1.0f / std::max(dt, 0.001f);
        fpsSmooth = eng::Lerp(fpsSmooth, instFps, 0.08f);
        msSmooth  = eng::Lerp(msSmooth, dt * 1000.0f, 0.08f);

        input.BeginFrame(hwnd);

        if (input.IsKeyPressed(VK_ESCAPE)) {
            menuOpen = !menuOpen;
            if (menuOpen) input.SetCursorLocked(hwnd, false);
        }
        if (input.IsKeyPressed(VK_F3)) {
            showProfiler = !showProfiler;
        }
        if (input.IsKeyPressed(VK_F5)) {
            renderer.ReloadShaders();
        }
        if (!menuOpen && input.IsMouseDown(0) && !ImGui::GetIO().WantCaptureMouse) {
            input.SetCursorLocked(hwnd, true);
        }
        if (menuOpen) {
            input.SetCursorLocked(hwnd, false);
        }

        if (cfg.autoTimeCycle) {
            cfg.timeOfDay += dt * 0.25f;
            if (cfg.timeOfDay >= 24.0f) cfg.timeOfDay -= 24.0f;
        }

        renderer.OnResize(g_winW, g_winH, cfg);

        player.Update(physics, traffic, assets, audio, input, cfg, menuOpen, dt);
        traffic.Update(physics, player.Position(physics, traffic), player.ActiveVehicleIdx(), player.WantedStars(), dt, totalTimeSec);
        player.CheckVehiclePlayerCollision(physics, traffic, audio, dt);
        int pedHits = traffic.ConsumePedHitCount();
        if (pedHits > 0) {
            audio.TriggerImpact(0.85f);
            player.AddCollisionShake(0.35f);
            player.AddWantedHeat(1.0f * static_cast<float>(pedHits));
        }
        physics.Step(dt);

        impacts.clear();
        physics.DrainImpacts(impacts);
        if (!impacts.empty()) {
            float maxSpd = 0.0f;
            for (const auto& im : impacts) maxSpd = std::max(maxSpd, im.speed);
            if (maxSpd > 5.5f) {
                float str = eng::Clamp((maxSpd - 5.0f) / 24.0f, 0.15f, 1.0f);
                audio.TriggerImpact(str);
                player.AddCollisionShake(str * 0.45f);
                if (maxSpd > 14.0f) {
                    player.AddWantedHeat(0.35f);
                }
            }
        }

        // Player Xenon Headlights + Nearest Flashing Police Lightbar -> Shader Dynamic Lights
        eng::Vec3 headPos{0.0f, 0.0f, 0.0f}, headDir{0.0f, 0.0f, 1.0f};
        float headIntensity = 0.0f;
        int actIdx = player.ActiveVehicleIdx();
        if (actIdx >= 0 && actIdx < static_cast<int>(traffic.Vehicles().size())) {
            const auto& car = traffic.Vehicles()[actIdx];
            if (car.useFullPhysics && car.phys) {
                eng::Vec3 cp = car.phys->Position(physics);
                eng::Vec3 cf = car.phys->Forward(physics);
                headDir = eng::Normalize({cf.x, cf.y - 0.10f, cf.z});
                headPos = cp + cf * 2.15f + eng::Vec3{0.0f, 0.72f, 0.0f};
                headIntensity = player.InVehicle() ? 1.0f : 0.45f;
            }
        }
        eng::Vec3 policePos{0.0f, 0.0f, 0.0f};
        float policeIntensity = 0.0f;
        traffic.FindNearestPoliceLight(physics, player.Position(physics, traffic), policePos, policeIntensity);
        renderer.SetDynamicLights(headPos, headDir, headIntensity, policePos, policeIntensity);

        renderer.BeginFrame(player.CurrentCamera(), cfg, totalTimeSec);
        world.SubmitToRenderer(renderer, physics);
        traffic.SubmitToRenderer(renderer, physics, assets, world.UnitBoxMesh(), totalTimeSec);
        player.SubmitPlayerToRenderer(renderer, assets);
        renderer.RenderWorld(cfg);

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ui.RenderHUDAndMenus(
            renderer, physics, world, assets, traffic, player,
            cfg, menuOpen, showProfiler, fpsSmooth, msSmooth, playerMoney
        );
        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        renderer.Present(cfg);
        input.EndFrame();
        ++frameCount;
        if (frameCount == 10) {
            eng::Log::Info("Smoke telemetry: 10 frames rendered (fps=%.1f, drawCalls=%u, shadowDraws=%u, tris=%u, joltBodies=%d)",
                           fpsSmooth, renderer.Stats().drawCalls, renderer.Stats().shadowDraws, renderer.Stats().triangles, physics.BodyCount());
        }
    }

    cfg.SaveToFile("graphics_settings.ini");
    eng::Log::Info("Session ended cleanly after %llu rendered frames.", static_cast<unsigned long long>(frameCount));

    input.SetCursorLocked(hwnd, false);
    player.Shutdown(physics);
    traffic.Shutdown(physics);
    world.Shutdown(physics);
    assets.Release();
    audio.Shutdown();
    physics.Shutdown();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    renderer.Shutdown();
    eng::Log::Shutdown();
    return 0;
}
