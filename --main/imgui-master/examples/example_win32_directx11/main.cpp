
#include "main.h"




class c_datos {
public:

    char Username[255] = "";
    char Password[255] = "";
    char license[255] = "";
    char Key[255] = "";


};

inline c_datos datos;


void ToggleClickability(bool clickable)
{
    if (!hwnd) return;

    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);

    if (clickable)
    {
        // Hacer la ventana clickable y visible
        exStyle = exStyle & ~WS_EX_TRANSPARENT;
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);

        // Asegurar que la ventana esté en primer plano
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);

        // Asegurar opacidad completa
        SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);

        // Mostrar ventana
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    else
    {
        // Hacer la ventana transparente a clics (dejar pasar clics al juego)
        exStyle = exStyle | WS_EX_TRANSPARENT;
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);

        // Mantener opacidad completa pero transparente a clics
        SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    }

    // Forzar redibujado de la ventana
    RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME);
}


// Efecto glow en el contorno sin rellenar el interior (ideal para ventanas semitransparentes)
inline void AddContourGlow(
    ImDrawList* draw,
    ImVec2 min,
    ImVec2 max,
    ImVec4 color,
    float spread = 18.0f,
    float rounding = 10.0f,
    int layers = 14,
    float intensity = 0.55f
)
{
    for (int i = 1; i <= layers; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(layers);
        float falloff = (1.0f - t);
        falloff = falloff * falloff; // Caída cuadrática más suave
        float alpha = color.w * intensity * falloff * 0.35f;
        float expand = t * spread;

        ImU32 layerCol = ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, alpha));
        draw->AddRect(
            ImVec2(min.x - expand, min.y - expand),
            ImVec2(max.x + expand, max.y + expand),
            layerCol,
            rounding + expand * 0.5f,
            0,
            2.2f
        );
    }

    // Borde neón principal definido
    ImU32 rimCol = ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, std::clamp(color.w * 0.90f, 0.0f, 1.0f)));
    draw->AddRect(min, max, rimCol, rounding, 0, 1.5f);
}

//barra de progreso login

void DrawCircularProgressBar(float progress, float thickness, ImU32 color, const char* label = "Cargando...", ImVec4 textColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f))
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return;

    const float clamped = std::clamp(progress, 0.0f, 1.0f);
    ImVec2 region_size = ImVec2(220.0f, 220.0f);
    ImVec2 avail = ImGui::GetContentRegionAvail();

    ImVec2 offset = ImVec2(
        std::max(0.0f, (avail.x - region_size.x) * 0.5f),
        std::max(0.0f, (avail.y - region_size.y) * 0.5f)
    );
    ImGui::SetCursorPos(ImGui::GetCursorPos() + offset);

    ImGui::InvisibleButton("circle_area", region_size);
    ImVec2 window_pos = ImGui::GetItemRectMin();

    float radius = std::min((std::min(region_size.x, region_size.y) - thickness * 2.0f) * 0.5f, 96.0f);
    ImVec2 center = ImVec2(window_pos.x + region_size.x * 0.5f, window_pos.y + region_size.y * 0.5f);

    const int num_segments = 100;
    float angle_start = -IM_PI / 2.0f;
    float angle_end = angle_start + (2.0f * IM_PI) * clamped;

    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    // Anillo de fondo sutil
    draw_list->AddCircle(center, radius, IM_COL32(45, 48, 58, 180), num_segments, thickness);

    // Arco de progreso
    if (clamped > 0.001f)
    {
        draw_list->PathClear();
        for (int i = 0; i <= num_segments; ++i)
        {
            float a = angle_start + ((float)i / (float)num_segments) * (angle_end - angle_start);
            draw_list->PathLineTo(ImVec2(center.x + cosf(a) * radius, center.y + sinf(a) * radius));
        }
        draw_list->PathStroke(color, false, thickness);
    }

    char pctBuf[16];
    snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(clamped * 100.0f));

    ImVec2 text_size = ImGui::CalcTextSize(label);
    ImVec2 pct_size = ImGui::CalcTextSize(pctBuf);
    draw_list->AddText(ImVec2(center.x - text_size.x * 0.5f, center.y - text_size.y - 2.0f), ImGui::GetColorU32(textColor), label);
    draw_list->AddText(ImVec2(center.x - pct_size.x * 0.5f, center.y + 4.0f), IM_COL32(180, 190, 210, 255), pctBuf);
}

void SetupImGuiStyle(float scale = 1.0f)
{
    ImGuiStyle& style = ImGui::GetStyle();

    style.Alpha = 1.0f;
    style.DisabledAlpha = 0.35f;
    style.WindowPadding = ImVec2(12.0f, 12.0f);
    style.WindowRounding = 10.0f;
    style.WindowBorderSize = 1.0f;
    style.WindowMinSize = ImVec2(20.0f, 32.0f);
    style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    style.WindowMenuButtonPosition = ImGuiDir_Right;
    style.ChildRounding = 8.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupRounding = 8.0f;
    style.PopupBorderSize = 1.0f;
    style.FramePadding = ImVec2(12.0f, 5.0f);
    style.FrameRounding = 5.0f;
    style.FrameBorderSize = 0.0f;
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
    style.CellPadding = ImVec2(8.0f, 4.0f);
    style.IndentSpacing = 12.0f;
    style.ColumnsMinSpacing = 6.0f;
    style.ScrollbarSize = 10.0f;
    style.ScrollbarRounding = 12.0f;
    style.GrabMinSize = 10.0f;
    style.GrabRounding = 5.0f;
    style.TabRounding = 5.0f;
    style.TabBorderSize = 0.0f;

    style.ColorButtonPosition = ImGuiDir_Right;
    style.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    style.SelectableTextAlign = ImVec2(0.0f, 0.0f);

    style.Colors[ImGuiCol_Text] = ImVec4(0.95f, 0.96f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.60f, 0.63f, 0.70f, 0.65f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.06f, 0.08f, 0.95f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.08f, 0.09f, 0.11f, 0.60f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.07f, 0.08f, 0.10f, 0.96f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.24f, 0.27f, 0.34f, 0.65f);
    style.Colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.12f, 0.13f, 0.17f, 0.90f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.17f, 0.19f, 0.24f, 0.95f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.25f, 0.32f, 1.0f);
    style.Colors[ImGuiCol_TitleBg] = ImVec4(0.05f, 0.05f, 0.07f, 1.0f);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.09f, 0.10f, 0.13f, 1.0f);
    style.Colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.05f, 0.05f, 0.07f, 0.50f);
    style.Colors[ImGuiCol_MenuBarBg] = ImVec4(0.10f, 0.11f, 0.14f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.04f, 0.04f, 0.05f, 0.50f);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.28f, 0.30f, 0.36f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.38f, 0.41f, 0.48f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.48f, 0.52f, 0.60f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.68f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.16f, 0.42f, 0.80f, 0.90f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.50f, 0.90f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.13f, 0.35f, 0.68f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.16f, 0.42f, 0.80f, 0.45f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.50f, 0.90f, 0.75f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.22f, 0.50f, 0.90f, 1.0f);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.24f, 0.27f, 0.34f, 0.55f);
    style.Colors[ImGuiCol_SeparatorHovered] = ImVec4(0.26f, 0.59f, 0.98f, 0.78f);
    style.Colors[ImGuiCol_SeparatorActive] = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.26f, 0.59f, 0.98f, 0.20f);
    style.Colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
    style.Colors[ImGuiCol_ResizeGripActive] = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
    style.Colors[ImGuiCol_Tab] = ImVec4(0.11f, 0.12f, 0.15f, 1.0f);
    style.Colors[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.50f, 0.90f, 0.80f);
    style.Colors[ImGuiCol_TabActive] = ImVec4(0.16f, 0.42f, 0.80f, 1.0f);
    style.Colors[ImGuiCol_TabUnfocused] = ImVec4(0.09f, 0.10f, 0.13f, 0.97f);
    style.Colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.13f, 0.26f, 0.44f, 1.0f);
    style.Colors[ImGuiCol_PlotLines] = ImVec4(0.85f, 0.90f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_PlotLinesHovered] = ImVec4(1.0f, 0.43f, 0.35f, 1.0f);
    style.Colors[ImGuiCol_PlotHistogram] = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.40f, 0.68f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.26f, 0.59f, 0.98f, 0.45f);
    style.Colors[ImGuiCol_DragDropTarget] = ImVec4(1.0f, 1.0f, 0.0f, 0.90f);
    style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.26f, 0.59f, 0.98f, 0.65f);
    style.Colors[ImGuiCol_NavWindowingHighlight] = ImVec4(1.0f, 1.0f, 1.0f, 0.50f);
    style.Colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.70f);
    style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.75f);

    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
}

// Main code
int maindll()
{

    //KeyAuthApp.init();
    // Make process DPI aware and obtain main monitor scale
    ImGui_ImplWin32_EnableDpiAwareness();
    float main_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(::MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    int width = GetSystemMetrics(SM_CXSCREEN);
    int height = GetSystemMetrics(SM_CYSCREEN);


    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = L"uwu";
    wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        wc.lpszClassName, nullptr,
        WS_POPUP,
        0, 0, width, height,
        nullptr, nullptr, wc.hInstance, nullptr
    );

    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

    if (!CreateDeviceD3D(hwnd))
    {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }


    // Show the window
    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls

    // Setup Dear ImGui style (una sola vez al iniciar)
    SetupImGuiStyle(main_scale);
    ImGuiStyle& style = ImGui::GetStyle();

    // Setup Platform/Renderer backends
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);



    //stilos para el panel iconos y imagines


    // AGREGAR FUENTES
    Inter_S = io.Fonts->AddFontFromMemoryTTF(&Inter_Semmi, sizeof Inter_Semmi, 14.5f, NULL, io.Fonts->GetGlyphRangesCyrillic());
    font::fuentezada = io.Fonts->AddFontFromMemoryTTF(&Inter_Semmi, sizeof(Inter_Semmi), 10.5f, NULL, io.Fonts->GetGlyphRangesCyrillic());
    Inter_S_1 = io.Fonts->AddFontFromMemoryTTF(&Inter_Semmi, sizeof Inter_Semmi, 16.f, NULL, io.Fonts->GetGlyphRangesCyrillic());
    Icon_Arrow = io.Fonts->AddFontFromMemoryTTF(&Arrow, sizeof Arrow, 6.f, NULL, io.Fonts->GetGlyphRangesCyrillic());
    ImFont* Nev1 = io.Fonts->AddFontFromMemoryTTF(&Nevan, sizeof Nevan, 25, NULL, io.Fonts->GetGlyphRangesCyrillic());





    if (image2::main == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, main_icon, sizeof(main_icon), &info, pump, &image2::main, 0);
    if (image2::gless == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, glass_icon, sizeof(glass_icon), &info, pump, &image2::gless, 0);
    if (image2::help == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, help_icon, sizeof(help_icon), &info, pump, &image2::help, 0);
    if (image2::settings == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, settings_icon, sizeof(settings_icon), &info, pump, &image2::settings, 0);
    if (image2::panel == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, world_icon, sizeof(world_icon), &info, pump, &image2::panel, 0);
    if (image2::other == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, other_icon, sizeof(other_icon), &info, pump, &image2::other, 0);
    if (image2::save == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, save_icon, sizeof(save_icon), &info, pump, &image2::save, 0);
    if (image2::login111 == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, logintaboxcy666666, sizeof(logintaboxcy666666), &info, pump, &image2::login111, 0);
    if (image2::Register111 == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, registertaboxcy666666, sizeof(registertaboxcy666666), &info, pump, &image2::Register111, 0);
    if (logo == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, logotype2, sizeof(logotype2), &info, pump, &logo, 0);
    if (fu1l == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, net2, sizeof(net2), &info, pump, &fu1l, 0);
    if (image2::rayo == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, rayoo, sizeof(rayoo), &info, pump, &image2::rayo, 0);
    if (image2::flecha == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, flechaa, sizeof(flechaa), &info, pump, &image2::flecha, 0);
    if (image2::ancla == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, anclaa, sizeof(anclaa), &info, pump, &image2::ancla, 0);
    if (image2::fastfire == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, fastfiree, sizeof(fastfiree), &info, pump, &image2::fastfire, 0);
    if (image2::tpenemy == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, tpenemyy, sizeof(tpenemyy), &info, pump, &image2::tpenemy, 0);
    if (image2::nieve == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, nievee, sizeof(nievee), &info, pump, &image2::nieve, 0);
    if (image2::ghost == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, ghosst, sizeof(ghosst), &info, pump, &image2::ghost, 0);
    if (image2::ffimagen == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, ffimagen, sizeof(ffimagen), &info, pump, &image2::ffimagen, 0);
    if (image2::ffimagenMAX == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, ffimagenMAX, sizeof(ffimagenMAX), &info, pump, &image2::ffimagenMAX, 0);
    if (image2::ffimagenTELA == nullptr) D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, ffimagenTELA, sizeof(ffimagenTELA), &info, pump, &image2::ffimagenTELA, 0);




    //lamar el boton togle antes del while loop
    ToggleClickability(isClickable);

    // Our state
    bool show_demo_window = true;
    bool show_another_window = false;
    ImVec4 clear_color = ImVec4(0.f, 0.f, 0.f, 0.f);

    // Main loop
    bool done = false;
    while (!done)
    {
        // Poll and handle messages (inputs, window resize, etc.)
        // See the WndProc() function below for our to dispatch events to the Win32 backend.
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done)
            break;

        // Handle window being minimized or screen locked
        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
        {
            ::Sleep(10);
            continue;
        }
        g_SwapChainOccluded = false;

        // Handle window resize (we don't resize directly in the WM_SIZE handler)
        if (g_ResizeWidth != 0 && g_ResizeHeight != 0)
        {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }



        // aqui llamamos el keybi tecla

        static int KeyHide = VK_INSERT;
        if (GetAsyncKeyState(KeyHide) & 1)
        {
            // Toggle basado en el estado actual de Main_Window para evitar desincronización
            // Forzar sincronización completa para asegurar que el panel siempre funcione
            // INDEPENDIENTE del estado de la partida
            if (!Main_Window)
            {
                // Mostrar panel
                Main_Window = true;
                Verified = true;
                isClickable = true;
                ToggleClickability(true);
            }
            else
            {
                // Ocultar panel
                Main_Window = false;
                Verified = false;
                isClickable = false;
                ToggleClickability(false);
            }


        }

        // Tecla DELETE para cerrar panel y matar emulador
        static int KeyKill = VK_DELETE;
        if (GetAsyncKeyState(KeyKill) & 1)
        {
            // Cerrar panel
            Main_Window = false;
            Verified = false;
            isClickable = false;
            ToggleClickability(isClickable);
            EnabledEsp = false;

            // Matar proceso del emulador si existe
            if (hdPlayerWindow != NULL)
            {
                DWORD processId = 0;
                GetWindowThreadProcessId(hdPlayerWindow, &processId);
                if (processId != 0)
                {
                    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, processId);
                    if (hProcess != NULL)
                    {
                        TerminateProcess(hProcess, 0);
                        CloseHandle(hProcess);
                    }
                }
                CloseHandle(hdPlayerWindow);
                hdPlayerWindow = NULL;
            }

            // Salir de la aplicación
            done = true;
            PostMessage(hwnd, WM_QUIT, 0, 0);
        }



        //// Start the Dear ImGui frame
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (EnabledEsp)
        {

            ESP_line();
        }

        // HUD de Keybinds siempre activo (incluso en lobby)
        DrawKeybindsHUD();

        // FOV siempre activo (incluso en lobby)
        DrawFOV();

        ImGuiStyle* style = &ImGui::GetStyle();
        const ImU32 accentCol = ImGui::GetColorU32(color_edit4);

        if (Main_Window)
        {
            const ImVec2 screenCenter = ImGui::GetMainViewport()->GetCenter();

            if (show_login && !loading)
            {
                ImGui::SetNextWindowPos(screenCenter, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(460, 380), ImGuiCond_Always);
                if (ImGui::Begin("Acceso al Panel", &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
                {
                    ImVec2 winPos = ImGui::GetWindowPos();
                    ImVec2 winSize = ImGui::GetWindowSize();
                    AddContourGlow(ImGui::GetBackgroundDrawList(), winPos, winPos + winSize, color_edit4, 18.0f, 10.0f, 14, 0.65f);

                    ImGui::Spacing();
                    ImGui::PushFont(Inter_S_1);
                    const char* authTitle = login ? "INICIAR SESION" : "CREAR CUENTA";
                    float titleW = ImGui::CalcTextSize(authTitle).x;
                    ImGui::SetCursorPosX((winSize.x - titleW) * 0.5f);
                    ImGui::TextColored(ImVec4(0.95f, 0.96f, 1.0f, 1.0f), "%s", authTitle);
                    ImGui::PopFont();

                    const char* authSub = login ? "Ingresa tus credenciales para continuar" : "Registra tu usuario y clave de licencia";
                    float subW = ImGui::CalcTextSize(authSub).x;
                    ImGui::SetCursorPosX((winSize.x - subW) * 0.5f);
                    ImGui::TextDisabled("%s", authSub);
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();

                    ImGui::SetCursorPosX(35.0f);
                    ImGui::BeginChild("auth_card", ImVec2(winSize.x - 70.0f, winSize.y - 125.0f), false);
                    {
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::InputTextWithHint("##user", "Usuario", datos.Username, sizeof(datos.Username));
                        ImGui::Spacing();

                        ImGui::SetNextItemWidth(-1.0f);
                        bool enterPressed = ImGui::InputTextWithHint("##pass", "Contrasena", datos.Password, sizeof(datos.Password), ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);

                        if (login)
                        {
                            ImGui::Spacing();
                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, color_edit4);
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color_edit4.x + 0.08f, color_edit4.y + 0.08f, color_edit4.z + 0.08f, 1.0f));
                            if (ImGui::Button("Iniciar Sesion", ImVec2(-1.0f, 36.0f)) || enterPressed)
                            {
                                //if (!KeyAuthApp.login(datos.Username, datos.Password))
                                //{
                                //    MessageBoxA(NULL, "error", NULL, NULL);
                                //}
                                loading = true;
                                progress1 = 0.0f;
                            }
                            ImGui::PopStyleColor(2);

                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.15f, 0.19f, 1.0f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.22f, 0.27f, 1.0f));
                            if (ImGui::Button("Crear cuenta nueva", ImVec2(-1.0f, 32.0f)))
                            {
                                registrard = true;
                                login = false;
                            }
                            ImGui::PopStyleColor(2);
                        }
                        else if (registrard)
                        {
                            ImGui::Spacing();
                            ImGui::SetNextItemWidth(-1.0f);
                            bool regEnter = ImGui::InputTextWithHint("##license", "Clave de licencia", datos.Key, sizeof(datos.Key), ImGuiInputTextFlags_EnterReturnsTrue);

                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, color_edit4);
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color_edit4.x + 0.08f, color_edit4.y + 0.08f, color_edit4.z + 0.08f, 1.0f));
                            if (ImGui::Button("Registrar", ImVec2(-1.0f, 36.0f)) || regEnter)
                            {
                                //if (!KeyAuthApp.regstr(datos.Username, datos.Password, datos.Key))
                                //{
                                //    MessageBoxA(NULL, "error", NULL, NULL);
                                //}
                                registrard = false;
                                login = true;
                            }
                            ImGui::PopStyleColor(2);

                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.15f, 0.19f, 1.0f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.22f, 0.27f, 1.0f));
                            if (ImGui::Button("Volver a Iniciar Sesion", ImVec2(-1.0f, 32.0f)))
                            {
                                registrard = false;
                                login = true;
                            }
                            ImGui::PopStyleColor(2);
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::End();
            }
            else if (loading && !authenticed)
            {
                ImGui::SetNextWindowPos(screenCenter, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(460, 380), ImGuiCond_Always);
                if (ImGui::Begin("Acceso al Panel", &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
                {
                    ImVec2 loadPos = ImGui::GetWindowPos();
                    ImVec2 loadSize = ImGui::GetWindowSize();
                    AddContourGlow(ImGui::GetBackgroundDrawList(), loadPos, loadPos + loadSize, color_edit4, 18.0f, 10.0f, 14, 0.65f);

                    ImVec4 textoColor = ImVec4(0.95f, 0.96f, 1.0f, 1.0f);
                    DrawCircularProgressBar(progress1, 7.0f, accentCol, "Cargando...", textoColor);

                    progress1 += load_speed * ImGui::GetIO().DeltaTime;
                    if (progress1 >= 1.0f)
                    {
                        loading = false;
                        authenticed = true;
                        show_login = false;

                        // Activar ADB automáticamente
                        initOffsets(0);
                        std::thread([]() {
                            hdPlayerWindow = INJECTESPADB();
                            while (EspADB != "The Abd is active!");
                            EnabledEsp = true;
                        }).detach();
                    }
                }
                ImGui::End();
            }

            if (authenticed)
            {
                ImGui::SetNextWindowPos(screenCenter, ImGuiCond_Once, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(1180, 660), ImGuiCond_Always);
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.05f, 0.07f, 0.88f));
                if (ImGui::Begin("panel principal", &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar))
                {
                    auto draw = ImGui::GetWindowDrawList();
                    auto background_list1 = ImGui::GetBackgroundDrawList();
                    ImVec2 pos = ImGui::GetWindowPos();
                    ImVec2 size = ImGui::GetWindowSize();
                    const float splitX = 148.0f;
                    const float headerH = 52.0f;

                    // Fondo de barra lateral y área principal
                    draw->AddRectFilled(pos, ImVec2(pos.x + splitX, pos.y + size.y), ImColor(13, 14, 19, 248), 10.f, ImDrawFlags_RoundCornersLeft);
                    draw->AddRectFilled(ImVec2(pos.x + splitX, pos.y), pos + size, ImColor(19, 20, 26, 248), 10.f, ImDrawFlags_RoundCornersRight);

                    // Efecto glow en todo el contorno del panel principal
                    AddContourGlow(background_list1, pos, pos + size, color_edit4, 22.0f, 10.0f, 16, 0.70f);

                    // Separadores de sidebar y barra superior
                    draw->AddLine(ImVec2(pos.x + splitX, pos.y + 12.f), ImVec2(pos.x + splitX, pos.y + size.y - 12.f), ImColor(55, 60, 78, 140), 1.0f);
                    draw->AddLine(ImVec2(pos.x + splitX + 16.f, pos.y + headerH), ImVec2(pos.x + size.x - 16.f, pos.y + headerH), ImColor(55, 60, 78, 120), 1.0f);

                    // Header lateral
                    ImGui::PushFont(Inter_S_1);
                    const char* header_text = "CHEAT PANEL";
                    ImVec2 header_size = ImGui::CalcTextSize(header_text);
                    draw->AddText(
                        ImVec2(pos.x + (splitX - header_size.x) * 0.5f, pos.y + 22.0f),
                        IM_COL32(255, 255, 255, 255),
                        header_text
                    );
                    ImGui::PopFont();

                    // Sub-línea de acento bajo el logo
                    draw->AddLine(
                        ImVec2(pos.x + 24.f, pos.y + 52.f),
                        ImVec2(pos.x + splitX - 24.f, pos.y + 52.f),
                        accentCol,
                        2.0f
                    );

                    // Título de sección y estado en barra superior
                    const char* sectionTitle = (active_tab == 0) ? "Combat / Aimbot" : (active_tab == 2 ? "Visuals / ESP" : "Configuracion");
                    ImGui::PushFont(Inter_S_1);
                    draw->AddText(ImVec2(pos.x + splitX + 24.f, pos.y + 18.f), IM_COL32(240, 244, 255, 255), sectionTitle);
                    ImGui::PopFont();

                    char statusRight[96];
                    snprintf(statusRight, sizeof(statusRight), "%.0f FPS  |  [INSERT] Ocultar  |  [DEL] Salir", ImGui::GetIO().Framerate);
                    float statusW = ImGui::CalcTextSize(statusRight).x;
                    draw->AddText(ImVec2(pos.x + size.x - statusW - 24.f, pos.y + 20.f), IM_COL32(150, 160, 180, 220), statusRight);

                    tab_alpha = ImLerp(tab_alpha, (page == active_tab) ? 1.f : 0.f, 15.f * ImGui::GetIO().DeltaTime);
                    if (tab_alpha < 0.01f && tab_add < 0.01f)
                        active_tab = page;

                    tab_alpha_1 = ImLerp(tab_alpha_1, (SkinsPage == active_tab_1) ? 1.f : 0.f, 22.f * ImGui::GetIO().DeltaTime);
                    if (tab_alpha_1 < 0.01f && tab_add_1 < 0.01f)
                        active_tab_1 = SkinsPage;

                    tab_alpha_2 = ImLerp(tab_alpha_2, (page_switch == active_tab_2) ? 1.f : 0.f, 15.f * ImGui::GetIO().DeltaTime);
                    if (tab_alpha_2 < 0.01f && tab_add_2 < 0.01f)
                        active_tab_2 = page_switch;

                    // Navegación lateral centrada
                    ImGui::BeginGroup();
                    {
                        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 28));
                        ImGui::SetCursorPos(ImVec2((splitX - 30.0f) * 0.5f, 95.0f));
                        ImGui::BeginGroup();
                        {
                            if (ImGui::Tab("mains", (ImTextureID)image2::main, 0 == page, ImVec2(30, 30), ImVec2(17, 17))) page = 0;
                            if (ImGui::Tab("help", (ImTextureID)image2::gless, 2 == page, ImVec2(30, 30), ImVec2(17, 13))) page = 2;
                            if (ImGui::Tab("settings", (ImTextureID)image2::settings, 6 == page, ImVec2(30, 30), ImVec2(17, 17))) page = 6;
                        }
                        ImGui::EndGroup();
                        ImGui::PopStyleVar();
                    }
                    ImGui::EndGroup();

                    auto DrawGroupBox = [&](const char* title, ImVec2 boxPos, ImVec2 boxSize)
                    {
                        ImVec2 windowPos = ImGui::GetWindowPos();
                        ImVec2 p1 = ImVec2(windowPos.x + boxPos.x, windowPos.y + boxPos.y);
                        ImVec2 p2 = ImVec2(p1.x + boxSize.x, p1.y + boxSize.y);

                        draw->AddRectFilled(p1, p2, IM_COL32(15, 16, 22, 235), 8.f);
                        AddContourGlow(draw, p1, p2, color_edit4, 6.0f, 8.0f, 5, 0.30f);

                        ImVec2 titleP1 = ImVec2(p1.x, p1.y);
                        ImVec2 titleP2 = ImVec2(p2.x, p1.y + 34.f);
                        draw->AddRectFilled(titleP1, titleP2, IM_COL32(23, 25, 34, 255), 8.f, ImDrawFlags_RoundCornersTop);
                        draw->AddLine(ImVec2(p1.x, p1.y + 34.f), ImVec2(p2.x, p1.y + 34.f), accentCol, 1.5f);
                        draw->AddText(ImVec2(p1.x + 14.f, p1.y + 9.f), IM_COL32(245, 248, 255, 255), title);
                    };

                    auto BeginGroupBox = [&](const char* title, const char* id, ImVec2 boxPos, ImVec2 boxSize)
                    {
                        DrawGroupBox(title, boxPos, boxSize);

                        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
                        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.f);
                        ImGui::SetCursorPos(ImVec2(boxPos.x + 14.f, boxPos.y + 42.f));
                        ImGui::BeginChild(id, ImVec2(boxSize.x - 28.f, boxSize.y - 52.f), false);
                    };

                    auto EndGroupBox = [&]()
                    {
                        ImGui::EndChild();
                        ImGui::PopStyleVar();
                        ImGui::PopStyleColor(2);
                    };

                    const float contentX = splitX + 24.f;
                    const float colW = 480.f;
                    const float colGap = 20.f;
                    const float col2X = contentX + colW + colGap;

                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, tab_alpha * style->Alpha);
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 10));
                    {
                        if (active_tab == 0)
                        {
                            BeginGroupBox("AIMBOT", "tab1_aimbot", ImVec2(contentX, 74), ImVec2(colW, 320));
                            {
                                ImGui::Checkbox2("AIMBOT RED", &AimbotRotation);
                                ImGui::Checkbox2("Aimbot Silent", &aimSilentEnabled);
                                ImGui::Combo("Bone Aim", &aimbot_bone_combo, aimbot_bone_list, IM_ARRAYSIZE(aimbot_bone_list));
                                ImGui::Checkbox2("Aim Fov", &ShowFov);
                                ImGui::Checkbox2("Info Box", &ESPInfoBox);
                                ImGui::Checkbox2("NoRecoil", &NoRecoil);
                            }
                            EndGroupBox();

                            BeginGroupBox("PULL & BONE", "tab1_pull", ImVec2(col2X, 74), ImVec2(colW, 320));
                            {
                                ImGui::Checkbox2("Pull Player", &PullPlayer);
                                ImGui::Spacing();
                                ImGui::Combo("Pull Bone", &SelectedPullBone, PullBoneOptions, IM_ARRAYSIZE(PullBoneOptions));
                                ImGui::Spacing();
                                ImGui::TextDisabled("Selecciona el hueso objetivo para Pull Player.");
                            }
                            EndGroupBox();

                            BeginGroupBox("EXTRAS", "tab1_extras", ImVec2(contentX, 412), ImVec2(colW * 2.f + colGap, 224));
                            {
                                ImGui::SliderInt("Fov", &FovAll, 0, 1000, "%d px");
                                ImGui::SliderInt("Tiros al Cuello", &neckShotsCount, 0, 5, "%d tiros");
                                ImGui::Separator();
                                ImGui::TextDisabled("FOV activo: %d px  |  Silent: %s", FovAll, aimSilentEnabled ? "ON" : "OFF");
                            }
                            EndGroupBox();
                        }

                        if (active_tab == 2)
                        {
                            BeginGroupBox("ESP PRINCIPAL", "tab2_esp", ImVec2(contentX, 74), ImVec2(colW, 562));
                            {
                                ImGui::Checkbox2("ESP LINE v2", &EspLineZ);
                                ImGui::Checkbox2("Esp Box", &ESPBox);
                                ImGui::Checkbox2("Esp Fill Box", &ESPFillBox);
                                ImGui::Checkbox2("Esp Name", &ESPNameZ);
                                ImGui::Checkbox2("Esp Skeleton", &ESPBones);
                                ImGui::Checkbox2("Esp Health", &ESPHealth);
                                ImGui::Checkbox2("Esp HealthMAX", &ESPHealthMAX);
                                ImGui::Checkbox2("Esp Weapon Icon", &EspWeaponsICON);
                                ImGui::Checkbox2("Esp Weapon Text", &EspWeaponsTex);
                                ImGui::Checkbox2("Esp Wukong", &ShowInvis);
                                ImGui::Checkbox2("ESP Distance", &ESPDisctanc);
                                ImGui::Separator();
                                ImGui::Checkbox2("ESP Line Center", &ESPLineCenter);
                                if (ImGui::IsItemClicked()) {
                                    EspLineZ = false;
                                    ESPLineBottom = false;
                                }
                                ImGui::Checkbox2("ESP Line Bottom", &ESPLineBottom);
                                if (ImGui::IsItemClicked()) {
                                    EspLineZ = false;
                                    ESPLineCenter = false;
                                }
                            }
                            EndGroupBox();

                            BeginGroupBox("CROSSHAIR & RADAR", "tab2_crosshair", ImVec2(col2X, 74), ImVec2(colW, 330));
                            {
                                ImGui::Checkbox2("Esp Box 3D", &EspBox3D);
                                ImGui::Checkbox2("Esp Radar 2D", &EspRadar2D);
                                ImGui::Separator();
                                ImGui::Checkbox2("ESP Crosshair", &ESPCrosshair);
                                if (ESPCrosshair) {
                                    ImGui::Combo("Crosshair Style", &ESPCrosshairStyle, "Cross\0Circle\0Dot\0");
                                    ImGui::SliderFloat("Crosshair Size", &ESPCrosshairSize, 5.0f, 30.0f, "%.1f");
                                    ImGui::ColorEdit4("Crosshair Color", (float*)&ESPCrosshairColor);
                                }
                            }
                            EndGroupBox();

                            BeginGroupBox("COLORES", "tab2_colors", ImVec2(col2X, 422), ImVec2(colW, 214));
                            {
                                ImGui::ColorEdit4("Color de Acento", (float*)&color_edit4, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar);
                                ImGui::TextDisabled("Personaliza el color principal de los bordes y acentos.");
                            }
                            EndGroupBox();
                        }

                        if (active_tab == 6)
                        {
                            BeginGroupBox("PANEL & ATAJOS", "tab6_settings", ImVec2(contentX, 74), ImVec2(colW, 320));
                            {
                                ImGui::Checkbox2("Mostrar HUD de Keybinds", &ShowKeybindsHUD);
                                ImGui::Separator();
                                ImGui::Text("Atajos del sistema:");
                                ImGui::BulletText("INSERT : Mostrar / Ocultar panel");
                                ImGui::BulletText("DELETE : Cerrar panel y emulador");
                            }
                            EndGroupBox();

                            BeginGroupBox("ESTADO", "tab6_status", ImVec2(col2X, 74), ImVec2(colW, 320));
                            {
                                ImGui::Text("Usuario: %s", datos.Username[0] ? datos.Username : "Invitado");
                                ImGui::Text("ESP: %s", EnabledEsp ? "Activo" : "Inactivo");
                                ImGui::Text("Estado ADB: %s", EspADB.empty() ? "En espera" : EspADB.c_str());
                                ImGui::Text("Rendimiento: %.1f FPS", ImGui::GetIO().Framerate);
                            }
                            EndGroupBox();

                            BeginGroupBox("APARIENCIA", "tab6_colors", ImVec2(contentX, 412), ImVec2(colW * 2.f + colGap, 224));
                            {
                                ImGui::ColorEdit4("Color Barra Menu", (float*)&color_edit4, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar);
                                ImGui::SliderFloat("Velocidad de Carga", &load_speed, 0.2f, 2.0f, "%.2fx");
                            }
                            EndGroupBox();
                        }
                    }
                    ImGui::PopStyleVar(2);
                }
                ImGui::End();
                ImGui::PopStyleColor();
            }
        }




        // Rendering
        ImGui::Render();
        const float clear_color_with_alpha[4] = { 0.f, 0.f, 0.f, 0.f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        // Present
        HRESULT hr = g_pSwapChain->Present(1, 0);   // Present with vsync
        //HRESULT hr = g_pSwapChain->Present(0, 0); // Present without vsync
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    // Cleanup
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}

//llamarlo como dll o exe

bool IsProcessAdmin()
{
    BOOL isAdmin = FALSE;
    PSID adminGroup = NULL;
    SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;

    if (AllocateAndInitializeSid(
        &NtAuthority,
        2,
        SECURITY_BUILTIN_DOMAIN_RID,
        DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0,
        &adminGroup))
    {
        CheckTokenMembership(NULL, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }

    return isAdmin == TRUE;
}

#ifdef _WIN64
BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved)
{
    switch (fdwReason)
    {
    case DLL_PROCESS_ATTACH:
    {
        DisableThreadLibraryCalls(hinstDLL);


        if (!IsProcessAdmin())
        {
            MessageBoxA(
                NULL,
                "ERROR:\n\nEl emulador NO se esta ejecutando como ADMINISTRADOR.\n\n"
                "Cierra el emulador y vuelvelo a ejecutar como administrador.", "",
                MB_ICONERROR | MB_OK
            );

            // ❌ Cancela la carga de la DLL
            return FALSE;
        }


        hThread1 = (HANDLE)_beginthreadex(
            nullptr,
            0,
            (_beginthreadex_proc_type)maindll,
            nullptr,
            0,
            nullptr
        );



        if (!hThread1)
            return FALSE;

        break;
    }

    case DLL_PROCESS_DETACH:
    {
        if (hCurrentUIThread) {
            WaitForSingleObject(hCurrentUIThread, INFINITE);
            CloseHandle(hCurrentUIThread);
        }

        if (hThread1) {
            WaitForSingleObject(hThread1, INFINITE);
            CloseHandle(hThread1);
        }

        break;
    }
    }
    return TRUE;
}
#endif


int APIENTRY WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    maindll();
    return 0;
}


// Helper functions



bool CreateDeviceD3D(HWND hWnd)
{
    // Setup swap chain
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; // <-- cambiado
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT res = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK)
        return false;

    // Transparencia DWM
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hWnd, &margins);

    DWM_BLURBEHIND bb = { 0 };
    bb.dwFlags = DWM_BB_ENABLE;
    bb.fEnable = TRUE;
    bb.hRgnBlur = NULL;
    DwmEnableBlurBehindWindow(hWnd, &bb);

    CreateRenderTarget();
    return true;
}


void CleanupDeviceD3D()
{
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = NULL; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = NULL; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = NULL; }
}

void CreateRenderTarget()
{
    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, NULL, &g_mainRenderTargetView);
    pBackBuffer->Release();
}

void CleanupRenderTarget()
{
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = NULL; }
}

// Forward declare message handler from imgui_impl_win32.cpp
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Win32 message handler
// You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
// - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
// - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
// Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
            return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam); // Queue resize
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) // Disable ALT application menu
            return 0;
        break;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
