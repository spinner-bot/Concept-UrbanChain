@echo off
setlocal

rem Build the Windows installer without relying on Tauri's NSIS download.
rem Steps: C++ core -> Tauri host (no bundling) -> NSIS setup.exe.

set "ROOT=%~dp0.."
set "VSPATH=%UC_VSPATH%"
if defined VSPATH goto :have_vs
if exist "D:\VisualStudio\Packages\VC\Auxiliary\Build\vcvars64.bat" (
    set "VSPATH=D:\VisualStudio\Packages"
    goto :have_vs
)
echo [installer] Visual Studio not found. Set UC_VSPATH.
exit /b 1

:have_vs
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
    echo [installer] Failed to initialize MSVC environment.
    exit /b 1
)
set "PATH=F:\dev-tools\node;F:\dev-tools\cargo\bin;%PATH%"

call "%~dp0build.bat"
if errorlevel 1 exit /b 1

pushd "%ROOT%\web"
call npm run tauri build -- --no-bundle
if errorlevel 1 (
    popd
    exit /b 1
)
popd

python "%~dp0stage_installer.py"
if errorlevel 1 exit /b 1

set "MAKENSIS=%LOCALAPPDATA%\tauri\NSIS\makensis.exe"
if not exist "%MAKENSIS%" set "MAKENSIS=C:\Program Files (x86)\NSIS\makensis.exe"
if not exist "%MAKENSIS%" (
    echo [installer] makensis.exe not found. Install NSIS 3.x or run a Tauri NSIS build once.
    exit /b 1
)

pushd "%ROOT%"
"%MAKENSIS%" /V2 "tools\installer.nsi"
if errorlevel 1 (
    popd
    exit /b 1
)
popd

python "%~dp0package_installer.py"
exit /b %errorlevel%
