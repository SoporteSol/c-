#include "game/GameUI.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace game {

namespace {

void DrawMinimap(
    const eng::Vec3& playerPos,
    float playerYaw,
    const WorldCity& world,
    const TrafficSystem& traffic,
    eng::PhysicsWorld& physics,
    int activeVehicleIdx,
    float scale)
{
    ImGui::SetNextWindowPos({18.0f * scale, ImGui::GetIO().DisplaySize.y - 208.0f * scale}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({190.0f * scale, 190.0f * scale}, ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(12, 16, 24, 210));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f * scale);

    if (ImGui::Begin("##Radar", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos();
        ImVec2 ws = ImGui::GetWindowSize();
        ImVec2 center{wp.x + ws.x * 0.5f, wp.y + ws.y * 0.5f};

        dl->PushClipRect(wp, {wp.x + ws.x, wp.y + ws.y}, true);
        float mapScale = 0.62f * scale;
        float cy = cosf(playerYaw), sy = sinf(playerYaw);

        auto toMap = [&](float wx, float wz) -> ImVec2 {
            float dx = wx - playerPos.x;
            float dz = wz - playerPos.z;
            float rx = dx * cy - dz * sy;
            float rz = dx * sy + dz * cy;
            return {center.x + rx * mapScale, center.y - rz * mapScale};
        };

        for (const auto& r : world.MinimapGeometry()) {
            ImVec2 p0 = toMap(r.minX, r.minZ);
            ImVec2 p1 = toMap(r.maxX, r.minZ);
            ImVec2 p2 = toMap(r.maxX, r.maxZ);
            ImVec2 p3 = toMap(r.minX, r.maxZ);

            ImU32 col = IM_COL32(42, 48, 60, 220);
            if (r.kind == 1)      col = IM_COL32(82, 92, 112, 235);
            else if (r.kind == 2) col = IM_COL32(28, 33, 44, 210);
            else if (r.kind == 3) col = IM_COL32(215, 145, 42, 220);
            dl->AddQuadFilled(p0, p1, p2, p3, col);
        }

        const auto& vehs = traffic.Vehicles();
        for (int i = 0; i < static_cast<int>(vehs.size()); ++i) {
            if (i == activeVehicleIdx) continue;
            eng::Vec3 vp = traffic.GetVehiclePosition(physics, i);
            ImVec2 mp = toMap(vp.x, vp.z);
            ImU32 col = vehs[i].isPolice ? IM_COL32(255, 70, 90, 255) : IM_COL32(110, 195, 255, 230);
            dl->AddCircleFilled(mp, vehs[i].isPolice ? 3.8f * scale : 2.8f * scale, col);
        }

        // Player arrow centered pointing UP
        float sz = 7.0f * scale;
        dl->AddTriangleFilled(
            {center.x, center.y - sz * 1.15f},
            {center.x - sz * 0.72f, center.y + sz * 0.75f},
            {center.x + sz * 0.72f, center.y + sz * 0.75f},
            IM_COL32(255, 220, 95, 255)
        );
        dl->PopClipRect();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

} // namespace

void GameUI::RenderHUDAndMenus(
    eng::Renderer& renderer,
    eng::PhysicsWorld& physics,
    const WorldCity& world,
    const AssetLibrary& assets,
    TrafficSystem& traffic,
    PlayerSystem& player,
    eng::GraphicsConfig& cfg,
    bool& menuOpen,
    bool& showProfiler,
    float fps,
    float frameMs,
    int playerMoney)
{
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float s = std::max(0.85f, std::min(disp.x / 1280.0f, 1.35f));

    eng::Vec3 pPos = player.Position(physics, traffic);
    float pYaw = player.Yaw(physics, traffic);
    const char* district = WorldCity::GetDistrictName(pPos.x, pPos.z);

    // 1. Top-Right HUD (Money, District, Wanted Stars, FPS)
    ImGui::SetNextWindowPos({disp.x - 275.0f * s, 16.0f * s}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({258.0f * s, 96.0f * s}, ImGuiCond_Always);
    ImGuiWindowFlags hudFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(12, 16, 24, 195));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f * s);
    if (ImGui::Begin("##TopHud", nullptr, hudFlags)) {
        ImGui::TextColored({0.42f, 0.92f, 0.52f, 1.0f}, "$ %d", playerMoney);
        ImGui::SameLine();
        ImGui::TextColored({0.85f, 0.88f, 0.94f, 0.75f}, " | %.0f FPS (%.1f ms)", fps, frameMs);
        ImGui::TextColored({0.58f, 0.84f, 1.0f, 1.0f}, "%s", district);

        int stars = player.WantedStars();
        char starBuf[32];
        snprintf(starBuf, sizeof(starBuf), "POLICIA: %c %c %c %c %c",
                 stars >= 1 ? '*' : '-', stars >= 2 ? '*' : '-', stars >= 3 ? '*' : '-',
                 stars >= 4 ? '*' : '-', stars >= 5 ? '*' : '-');
        ImVec4 starCol = (stars > 0) ? ImVec4{1.0f, 0.38f, 0.38f, 1.0f} : ImVec4{0.92f, 0.78f, 0.34f, 0.85f};
        ImGui::TextColored(starCol, "%s", starBuf);
        ImGui::TextColored({0.78f, 0.82f, 0.88f, 0.8f}, "%s | [C] %s",
                           player.InVehicle() ? "CONDUCIENDO" : "A PIE",
                           player.CameraModeName());
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 2. Minimap Radar
    DrawMinimap(pPos, pYaw, world, traffic, physics, player.InVehicle() ? player.ActiveVehicleIdx() : -1, s);

    // 3. Bottom-Right Speedometer / RPM / Gear / Nitro
    ImGui::SetNextWindowPos({disp.x - 285.0f * s, disp.y - 126.0f * s}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({268.0f * s, 110.0f * s}, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(12, 16, 24, 195));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f * s);
    if (ImGui::Begin("##SpeedoHud", nullptr, hudFlags)) {
        if (player.InVehicle() && player.ActiveVehicleIdx() < static_cast<int>(traffic.Vehicles().size())) {
            const auto& v = traffic.Vehicles()[player.ActiveVehicleIdx()];
            float kmh = v.phys ? v.phys->SpeedKmh(physics) : 0.0f;
            float rpm = v.phys ? v.phys->RPM() : 1000.0f;
            float rpmNorm = v.phys ? eng::Clamp((rpm - v.phys->MinRPM()) / std::max(1.0f, v.phys->MaxRPM() - v.phys->MinRPM()), 0.0f, 1.0f) : 0.1f;
            int gear = v.phys ? v.phys->Gear() : 1;
            float nitro = v.phys ? v.phys->NitroAmount() : 1.0f;

            char gearStr[8];
            if (gear < 0) snprintf(gearStr, sizeof(gearStr), "R");
            else if (gear == 0) snprintf(gearStr, sizeof(gearStr), "N");
            else snprintf(gearStr, sizeof(gearStr), "M%d", gear);

            ImGui::TextColored({1.0f, 1.0f, 1.0f, 1.0f}, "%.0f KM/H", kmh);
            ImGui::SameLine();
            ImGui::TextColored({0.95f, 0.78f, 0.25f, 1.0f}, "  [%s] %.0f RPM", gearStr, rpm);

            ImVec4 rpmCol = (rpmNorm > 0.85f) ? ImVec4{0.96f, 0.22f, 0.22f, 1.0f} : ImVec4{0.25f, 0.84f, 0.98f, 1.0f};
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, rpmCol);
            ImGui::ProgressBar(rpmNorm, {-1.0f, 11.0f * s}, "");
            ImGui::PopStyleColor();

            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4{0.96f, 0.68f, 0.12f, 1.0f});
            ImGui::ProgressBar(nitro, {-1.0f, 11.0f * s}, "NITRO (Shift)");
            ImGui::PopStyleColor();

            ImGui::TextColored({0.72f, 0.76f, 0.84f, 0.85f}, "[E] Salir | [Espacio] Freno Mano | [R] Enderezar | [ESC] Menu");
        } else {
            const auto& cp = player.Character();
            float spdMs = cp.HorizontalSpeed();
            const char* stance = "DETENIDO";
            if (cp.IsStumbling())          stance = "ATURDIDO";
            else if (!cp.IsGrounded())     stance = "EN EL AIRE";
            else if (cp.IsCrouching())     stance = (spdMs > 0.3f) ? "SIGILO AGACHADO" : "AGACHADO";
            else if (spdMs > 5.4f)         stance = "SPRINT";
            else if (spdMs > 2.4f)         stance = "TROTANDO";
            else if (spdMs > 0.3f)         stance = "CAMINANDO";

            ImGui::TextColored({0.95f, 0.96f, 0.99f, 1.0f}, "%s  |  %.1f KM/H", stance, spdMs * 3.6f);
            float stam = cp.Stamina();
            ImVec4 stamCol = (stam < 0.25f) ? ImVec4{0.96f, 0.30f, 0.25f, 1.0f} : ImVec4{0.28f, 0.88f, 0.56f, 1.0f};
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, stamCol);
            ImGui::ProgressBar(stam, {-1.0f, 10.0f * s}, "RESISTENCIA");
            ImGui::PopStyleColor();

            if (player.NearEnterableVehicle()) {
                ImGui::TextColored({0.42f, 0.96f, 0.56f, 1.0f}, "Pulsa [E] para subir al vehiculo cercano");
            } else {
                ImGui::TextColored({0.78f, 0.82f, 0.88f, 0.88f}, "[Ctrl] Agachar | [Alt] Lento | [Shift] Correr");
            }
            ImGui::TextColored({0.70f, 0.75f, 0.82f, 0.8f}, "[Espacio] Saltar | [C] Camara | [ESC] Menu");
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 4. Studio Profiler Overlay (F3)
    if (showProfiler) {
        const auto& rs = renderer.Stats();
        const auto& dev = renderer.Device();
        ImGui::SetNextWindowPos({18.0f * s, 16.0f * s}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({350.0f * s, 185.0f * s}, ImGuiCond_Once);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(10, 14, 20, 220));
        if (ImGui::Begin("Diagnostico de Motor [F3]", &showProfiler)) {
            ImGui::Text("GPU: %s (%d MB)", dev.AdapterName().c_str(), dev.AdapterVramMB());
            ImGui::Text("Resolucion interna: %dx%d (Ventana %dx%d)",
                        dev.RenderWidth(), dev.RenderHeight(), dev.WindowWidth(), dev.WindowHeight());
            ImGui::Text("FPS: %.1f (%.2f ms) | Jolt step: %.2f ms", fps, frameMs, physics.LastStepMs());
            ImGui::Text("DrawCalls: %u | ShadowDraws: %u | Culled: %u", rs.drawCalls, rs.shadowDraws, rs.culledDraws);
            ImGui::Text("Triangulos escena: %u | Cuerpos Jolt: %d", rs.triangles, physics.BodyCount());
            ImGui::Text("Pos: (%.1f, %.1f, %.1f) | Modelos: %d / 10", pPos.x, pPos.y, pPos.z, assets.loadedCount);
            if (ImGui::Button("Recargar Shaders [F5]")) {
                renderer.ReloadShaders();
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
    }

    // 5. Full Customizable Graphics + World Pause Menu (ESC)
    if (menuOpen) {
        ImGui::SetNextWindowPos({disp.x * 0.5f, disp.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::SetNextWindowSize({560.0f * s, 610.0f * s}, ImGuiCond_Always);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(14, 18, 28, 244));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f * s);

        if (ImGui::Begin("APEX STUDIO ENGINE - CONFIGURACION", &menuOpen, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize)) {
            if (ImGui::BeginTabBar("StudioTabs")) {
                if (ImGui::BeginTabItem("Graficos (Personalizable)")) {
                    const char* presetLabels[] = {
                        "Bajo (Rendimiento)", "Medio (Equilibrado UHD)", "Alto (GPU Dedicada)", "Ultra (Fotorrealista)", "Personalizado"
                    };
                    int pIdx = static_cast<int>(cfg.preset);
                    if (ImGui::Combo("Preset de Calidad", &pIdx, presetLabels, 5)) {
                        cfg.ApplyPreset(static_cast<eng::GraphicsPreset>(pIdx));
                    }

                    ImGui::SeparatorText("Resolucion y Rendimiento");
                    if (ImGui::SliderFloat("Escala de Resolucion", &cfg.renderScale, 0.50f, 1.25f, "%.2fx")) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    if (ImGui::SliderFloat("Distancia de Dibujado (m)", &cfg.drawDistance, 250.0f, 1400.0f, "%.0f m")) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    if (ImGui::Checkbox("VSync", &cfg.vsync)) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    ImGui::SameLine();
                    int fpsOpts[] = {0, 30, 60, 120, 144};
                    const char* fpsLabels[] = {"Sin limite", "30 FPS", "60 FPS", "120 FPS", "144 FPS"};
                    int curFpsIdx = 0;
                    for (int k = 0; k < 5; ++k) if (cfg.fpsLimit == fpsOpts[k]) curFpsIdx = k;
                    ImGui::SetNextItemWidth(140.0f * s);
                    if (ImGui::Combo("Limite FPS", &curFpsIdx, fpsLabels, 5)) {
                        cfg.fpsLimit = fpsOpts[curFpsIdx];
                    }

                    ImGui::SeparatorText("Sombras CSM e Iluminacion PBR");
                    int sResOpts[] = {512, 1024, 2048, 4096};
                    const char* sResLabels[] = {"512 px", "1024 px", "2048 px", "4096 px (Ultra)"};
                    int sIdx = 1;
                    for (int k = 0; k < 4; ++k) if (cfg.shadowMapRes == sResOpts[k]) sIdx = k;
                    if (ImGui::Combo("Resolucion de Sombras", &sIdx, sResLabels, 4)) {
                        cfg.shadowMapRes = sResOpts[sIdx];
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    if (ImGui::SliderInt("Cascadas CSM", &cfg.shadowCascades, 0, 3)) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    const char* pcfLabels[] = {"Basico (1-tap)", "Suave (4-tap PCF)", "Ultra (9-tap PCF)"};
                    if (ImGui::Combo("Suavizado Sombras (PCF)", &cfg.shadowPcfQuality, pcfLabels, 3)) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    const char* ssaoLabels[] = {"Desactivado", "Medio (Half-Res 8-tap)", "Alto (Full-Res 16-tap)"};
                    if (ImGui::Combo("Calidad SSAO", &cfg.ssaoQuality, ssaoLabels, 3)) {
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }
                    if (ImGui::Checkbox("Normal Maps (Relieve PBR)", &cfg.enableNormalMaps)) cfg.preset = eng::GraphicsPreset::Custom;
                    if (ImGui::Checkbox("Reflejos IBL en Carroceria y Cristal", &cfg.enableIBL)) cfg.preset = eng::GraphicsPreset::Custom;

                    int anisoOpts[] = {1, 4, 8, 16};
                    const char* anisoLabels[] = {"1x (Off)", "4x", "8x", "16x"};
                    int aIdx = 2;
                    for (int k = 0; k < 4; ++k) if (cfg.anisotropy == anisoOpts[k]) aIdx = k;
                    if (ImGui::Combo("Filtrado Anisotropico", &aIdx, anisoLabels, 4)) {
                        cfg.anisotropy = anisoOpts[aIdx];
                        cfg.preset = eng::GraphicsPreset::Custom;
                    }

                    ImGui::SeparatorText("Postproceso y Atmosfera");
                    if (ImGui::Checkbox("Bloom HDR", &cfg.enableBloom)) cfg.preset = eng::GraphicsPreset::Custom;
                    ImGui::SameLine();
                    if (ImGui::Checkbox("Antialiasing FXAA", &cfg.enableFXAA)) cfg.preset = eng::GraphicsPreset::Custom;
                    ImGui::SameLine();
                    if (ImGui::Checkbox("Rayos Solares", &cfg.enableVolumetric)) cfg.preset = eng::GraphicsPreset::Custom;
                    if (ImGui::SliderFloat("Intensidad Bloom", &cfg.bloomIntensity, 0.0f, 1.5f, "%.2f")) cfg.preset = eng::GraphicsPreset::Custom;
                    ImGui::SliderFloat("Humedad Asfalto (Charcos)", &cfg.roadWetness, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Hora del Dia", &cfg.timeOfDay, 0.0f, 23.95f, "%.1f h");
                    ImGui::Checkbox("Ciclo Dia/Noche Automatico", &cfg.autoTimeCycle);
                    ImGui::SliderFloat("Campo de Vision (FOV)", &cfg.fovDegrees, 55.0f, 95.0f, "%.0f deg");

                    ImGui::Separator();
                    if (ImGui::Button("Guardar Configuracion")) {
                        cfg.Clamp();
                        cfg.SaveToFile("graphics_settings.ini");
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Autodetectar para GPU")) {
                        cfg.AutoSelectForAdapter(renderer.Device().AdapterName());
                    }
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Mundo, Vehiculos y Audio")) {
                    ImGui::Text("Catalogo activo: %d / 10 modelos .glb PBR + 8 packs de textura", assets.loadedCount);
                    ImGui::SliderFloat("Volumen Maestro (miniaudio)", &cfg.masterVolume, 0.0f, 1.0f, "%.2f");

                    ImGui::SeparatorText("Viaje Rapido entre Ciudades y Zonas 3D");
                    if (ImGui::Button("Sunset Bay (Inicio)", {250.0f * s, 0})) {
                        player.FastTravel(physics, traffic, {0.0f, 0.8f, 34.0f}, 0.0f); menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Autopista Elevada (Rampa 3D)", {250.0f * s, 0})) {
                        player.FastTravel(physics, traffic, {-42.0f, 6.2f, 0.0f}, 0.0f); menuOpen = false;
                    }
                    if (ImGui::Button("Metropolis Downtown (Norte)", {250.0f * s, 0})) {
                        player.FastTravel(physics, traffic, {0.0f, 0.8f, kIslandStride}, 0.0f); menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Palm Harbor (Oeste)", {250.0f * s, 0})) {
                        player.FastTravel(physics, traffic, {-kIslandStride, 0.8f, 0.0f}, eng::kHalfPi); menuOpen = false;
                    }
                    if (ImGui::Button("Bayside Port (Noroeste)", {250.0f * s, 0})) {
                        player.FastTravel(physics, traffic, {-kIslandStride, 0.8f, kIslandStride}, eng::kPi); menuOpen = false;
                    }

                    ImGui::SeparatorText("Cambiar Vehiculo Principal");
                    if (ImGui::Button("Lamborghini Aventador", {165.0f * s, 0})) {
                        player.SpawnOrSwapHeroVehicle(physics, traffic, assets, 0); menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Superdeportivo Concept", {175.0f * s, 0})) {
                        player.SpawnOrSwapHeroVehicle(physics, traffic, assets, 1); menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Sport Coupe", {145.0f * s, 0})) {
                        player.SpawnOrSwapHeroVehicle(physics, traffic, assets, 2); menuOpen = false;
                    }
                    if (ImGui::Button("Patrulla Interceptor", {165.0f * s, 0})) {
                        player.SpawnOrSwapHeroVehicle(physics, traffic, assets, 3); menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Camion Pesado", {165.0f * s, 0})) {
                        player.SpawnOrSwapHeroVehicle(physics, traffic, assets, 4); menuOpen = false;
                    }

                    ImGui::SeparatorText("Utilidades");
                    if (ImGui::Button("Enderezar Vehiculo [R]")) {
                        if (player.InVehicle() && traffic.Vehicles()[player.ActiveVehicleIdx()].phys) {
                            traffic.Vehicles()[player.ActiveVehicleIdx()].phys->RecoverUpright(physics);
                        }
                        menuOpen = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Limpiar Busqueda Policial")) {
                        player.ClearWanted();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Volver al Juego [ESC]")) {
                        menuOpen = false;
                    }
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
}

} // namespace game
