@echo off
setlocal

set "VSPATH=%UC_VSPATH%"
if defined VSPATH goto :have_vs

if exist "D:\VisualStudio\Packages\VC\Auxiliary\Build\vcvars64.bat" (
    set "VSPATH=D:\VisualStudio\Packages"
    goto :have_vs
)

set "VSWHERE=C:\Progra~2\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" goto :query_vs

echo [build] vswhere.exe not found.
exit /b 1

:query_vs
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo [build] Visual Studio installation not found.
    exit /b 1
)

:have_vs
rem vcvars calls vswhere internally; add the VS Installer directory to PATH
rem to avoid the harmless "vswhere.exe not found" warning.
if exist "C:\Program Files (x86)\Microsoft Visual Studio\Installer" (
    set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
    echo [build] Failed to initialize MSVC environment.
    exit /b 1
)

set "CMAKE=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "NINJA_DIR=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
set "PATH=%NINJA_DIR%;%PATH%"

set "QT_PATH=%UC_QT_PATH%"
if defined QT_PATH goto :have_qt
if exist "F:\dev-tools\6.8.3\msvc2022_64\lib\cmake\Qt6\Qt6Config.cmake" set "QT_PATH=F:\dev-tools\6.8.3\msvc2022_64"
:have_qt

set "QT_ARG="
if not defined QT_PATH goto :no_qt
set "QT_ARG=-DCMAKE_PREFIX_PATH=%QT_PATH%"
set "PATH=%QT_PATH%\bin;%PATH%"
:no_qt

set "UC_RETRIED=0"

:uc_configure
"%CMAKE%" -S "%~dp0.." -B "%~dp0..\build" -G Ninja -DCMAKE_BUILD_TYPE=Release %QT_ARG%
if errorlevel 1 goto :uc_clean_retry

"%CMAKE%" --build "%~dp0..\build"
if errorlevel 1 goto :uc_clean_retry

echo [build] OK
exit /b 0

:uc_clean_retry
rem A stale CMake cache may be incompatible with the current CMake/VS environment.
rem It can fail during configure, or later when ninja re-runs CMake. Clear only
rem the cache metadata (source and built exe files are untouched) and retry once.
if "%UC_RETRIED%"=="1" (
    echo [build] Build failed after clearing the stale CMake cache.
    exit /b 1
)
set "UC_RETRIED=1"
echo [build] Configure/build failed; clearing stale CMake cache and retrying...
if exist "%~dp0..\build\CMakeCache.txt" del /f /q "%~dp0..\build\CMakeCache.txt" >nul 2>nul
if exist "%~dp0..\build\CMakeFiles" rmdir /s /q "%~dp0..\build\CMakeFiles" >nul 2>nul
goto :uc_configure
