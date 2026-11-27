cmake_minimum_required(VERSION 3.20)
project(ImGuiStarterApp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

add_executable(${PROJECT_NAME} WIN32
    src/main.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwmapi
)

if(MINGW)
    target_link_options(${PROJECT_NAME} PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -mwindows
    )
endif()

add_executable(Juego3D WIN32
    src/game3d.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(Juego3D PRIVATE
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_link_libraries(Juego3D PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwmapi
)

if(MINGW)
    target_link_options(Juego3D PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -mwindows
    )
endif()

add_executable(Minecraft3D WIN32
    src/minecraft.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(Minecraft3D PRIVATE
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_link_libraries(Minecraft3D PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwmapi
)

if(MINGW)
    target_link_options(Minecraft3D PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -mwindows
    )
endif()

# Jolt Physics v5.7.0 (MinGW-safe studio configuration)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/JoltPhysics/Build third_party/JoltPhysics_build)

add_library(StudioEngine STATIC
    engine/core/Log.cpp
    engine/core/Input.cpp
    engine/core/GraphicsConfig.cpp
    engine/renderer/RenderDevice.cpp
    engine/renderer/ShaderLibrary.cpp
    engine/renderer/TextureFactory.cpp
    engine/renderer/GltfAsset.cpp
    engine/renderer/ShadowSystem.cpp
    engine/renderer/Renderer.cpp
    engine/physics/PhysicsWorld.cpp
    engine/physics/VehiclePhysics.cpp
    engine/physics/CharacterPhysics.cpp
    engine/audio/AudioEngine.cpp
)

target_include_directories(StudioEngine PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/JoltPhysics
)

target_link_libraries(StudioEngine PUBLIC
    Jolt
    d3d11
    dxgi
    d3dcompiler
    dwmapi
    ole32
    winmm
    uuid
)

add_executable(GTA3D WIN32
    game/main.cpp
    game/WorldCity.cpp
    game/TrafficSystem.cpp
    game/PlayerSystem.cpp
    game/GameUI.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(GTA3D PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(GTA3D PRIVATE StudioEngine)

if(MINGW)
    target_link_options(GTA3D PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -mwindows
    )
endif()
