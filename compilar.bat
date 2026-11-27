@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo ==========================================
echo   Compilando ImGuiStarterApp (Release)
echo ==========================================
echo.

REM Cerrar si esta abierto para evitar bloqueo del .exe
taskkill /F /IM ImGuiStarterApp.exe >nul 2>&1

if not exist "build\CMakeCache.txt" (
    echo [1/3] Configurando proyecto con CMake...
    cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
    if errorlevel 1 goto :error
) else (
    echo [1/3] Configuracion existente detectada en build\
)

echo.
echo [2/3] Compilando...
cmake --build build -j
if errorlevel 1 goto :error

echo.
echo [3/3] Copiando ejecutable...
copy /Y "build\ImGuiStarterApp.exe" "ImGuiStarterApp.exe" >nul
if errorlevel 1 goto :error

echo.
echo ==========================================
echo   COMPILACION EXITOSA: ImGuiStarterApp.exe
echo ==========================================
if /I not "%~1"=="--nopause" pause
exit /b 0

:error
echo.
echo [ERROR] La compilacion fallo. Revisa los mensajes anteriores.
if /I not "%~1"=="--nopause" pause
exit /b 1
