@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo ==========================================
echo   Compilando Minecraft3D (Release)
echo ==========================================
echo.

REM Cerrar si esta abierto para evitar bloqueo del .exe
taskkill /F /IM Minecraft3D.exe >nul 2>&1

if not exist "build\CMakeCache.txt" (
    echo [1/3] Configurando proyecto con CMake...
    cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
    if errorlevel 1 goto :error
) else (
    echo [1/3] Configuracion existente detectada en build\
)

echo.
echo [2/3] Compilando Minecraft3D...
cmake --build build --target Minecraft3D -j
if errorlevel 1 goto :error

echo.
echo [3/3] Copiando ejecutable...
copy /Y "build\Minecraft3D.exe" "Minecraft3D.exe" >nul
if errorlevel 1 goto :error

echo.
echo ==========================================
echo   COMPILACION EXITOSA: Minecraft3D.exe
echo ==========================================
if /I not "%~1"=="--nopause" pause
exit /b 0

:error
echo.
echo [ERROR] La compilacion fallo. Revisa los mensajes anteriores.
if /I not "%~1"=="--nopause" pause
exit /b 1
