@echo off
chcp 65001 >nul
setlocal EnableExtensions
cd /d "%~dp0"
set "ROOT=%CD%"
title Concept UrbanChain 启动器

echo.
echo  ==========================================
echo   Concept UrbanChain 5  桌面端启动器
echo  ==========================================
echo.

set "NEEDS_BUILD="
if not exist "%ROOT%\build\uc_sidecar.exe" (
    set "NEEDS_BUILD=1"
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -Command "$exe=Get-Item -LiteralPath '%ROOT%\build\uc_sidecar.exe'; $sources=@('%ROOT%\src','%ROOT%\tools','%ROOT%\third_party','%ROOT%\CMakeLists.txt') | Where-Object { Test-Path -LiteralPath $_ }; $newer=Get-ChildItem -LiteralPath $sources -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt $exe.LastWriteTime } | Select-Object -First 1; if($newer){exit 0}else{exit 1}"
    if not errorlevel 1 set "NEEDS_BUILD=1"
)

if defined NEEDS_BUILD (
    echo [1/3] 检测到源码更新，正在构建 C++ 核心...
    call "%ROOT%\tools\build.bat"
    if errorlevel 1 (
        echo.
        echo [错误] C++ 核心构建失败，请检查 Visual Studio / CMake 环境。
        pause
        exit /b 1
    )
) else (
    echo [1/3] C++ sidecar 已就绪。
)

if not exist "%ROOT%\web\node_modules" (
    echo [2/3] 首次启动：正在安装前端依赖...
    pushd "%ROOT%\web"
    call npm install
    if errorlevel 1 (
        popd
        echo.
        echo [错误] npm install 失败。
        pause
        exit /b 1
    )
    popd
) else (
    echo [2/3] 前端依赖已就绪。
)

powershell -NoProfile -ExecutionPolicy Bypass -Command "$c=New-Object Net.Sockets.TcpClient; try{$c.Connect('127.0.0.1',5175);$c.Close();exit 0}catch{exit 1}"
if errorlevel 1 (
    echo [3/3] 正在启动 Vite 开发服务器...
    start "UC Vite" /min cmd /c "cd /d "%ROOT%\web" && npm run dev -- --port 5175"
) else (
    echo [3/3] Vite 开发服务器已在运行。
)

echo       等待界面服务就绪...
powershell -NoProfile -ExecutionPolicy Bypass -Command "for($i=0;$i -lt 120;$i++){ $c=New-Object Net.Sockets.TcpClient; try{$c.Connect('127.0.0.1',5175);$c.Close();exit 0}catch{Start-Sleep -Milliseconds 500} }; exit 1"
if errorlevel 1 (
    echo.
    echo [错误] Vite 未能在 60 秒内启动。
    pause
    exit /b 1
)

set "APP=%ROOT%\web\src-tauri\target\debug\concept-urbanchain-desktop.exe"
if exist "F:\dev-tools\build\uc-tauri\debug\concept-urbanchain-desktop.exe" set "APP=F:\dev-tools\build\uc-tauri\debug\concept-urbanchain-desktop.exe"

if not exist "%APP%" (
    echo       首次启动：正在构建桌面端...
    pushd "%ROOT%\web\src-tauri"
    cargo build
    if errorlevel 1 (
        popd
        echo.
        echo [错误] 桌面端构建失败。
        pause
        exit /b 1
    )
    popd
    if exist "F:\dev-tools\build\uc-tauri\debug\concept-urbanchain-desktop.exe" set "APP=F:\dev-tools\build\uc-tauri\debug\concept-urbanchain-desktop.exe"
)

if not exist "%APP%" (
    echo [错误] 未找到桌面端可执行文件。
    pause
    exit /b 1
)

echo       启动 Concept UrbanChain...
start "" /normal "%APP%"
exit /b 0
