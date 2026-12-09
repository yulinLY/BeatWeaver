@echo off
rem ===========================================================================
rem  build_ui.bat  -  Build BeatWeaver Studio (Qt6 GUI)
rem  ---------------------------------------------------------------------------
rem  Auto-detect: Qt6 (msvc2022_64) + Visual Studio + CMake + Ninja
rem  Output     : <project root>\BeatWeaver.exe
rem ===========================================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "UI=%CD%\ui"
set "OUTBASE=%CD%\misc\ui_build"
set "QT_ROOT="

rem ---------------------------------------------------------------- detect Qt
if exist "C:\Qt\6.12.0\msvc2022_64\lib\cmake\Qt6\Qt6Config.cmake" set "QT_ROOT=C:\Qt\6.12.0\msvc2022_64"
if not defined QT_ROOT (
    for /d %%V in ("C:\Qt\6.*") do (
        if not defined QT_ROOT if exist "%%V\msvc2022_64\lib\cmake\Qt6\Qt6Config.cmake" set "QT_ROOT=%%V\msvc2022_64"
    )
)
if not defined QT_ROOT (
    echo [ui] BUILD FAILED: Qt6 msvc2022_64 not found
    echo [ui] Expected: C:\Qt\6.x.x\msvc2022_64
    exit /b 1
)
echo [ui] Qt      : %QT_ROOT%

rem ------------------------------------------------------------- detect CMake
set "CMAKE="
if exist "C:\Qt\Tools\CMake_64\bin\cmake.exe" set "CMAKE=C:\Qt\Tools\CMake_64\bin\cmake.exe"
if not defined CMAKE where cmake.exe >nul 2>&1 && set "CMAKE=cmake.exe"
if not defined CMAKE (
    echo [ui] BUILD FAILED: cmake.exe not found
    exit /b 1
)
echo [ui] CMake   : %CMAKE%

rem ------------------------------------------------------------- detect Ninja
set "NINJA="
if exist "C:\Qt\Tools\Ninja\ninja.exe" set "NINJA=C:\Qt\Tools\Ninja\ninja.exe"
if not defined NINJA where ninja.exe >nul 2>&1 && set "NINJA=ninja.exe"
echo [ui] Ninja   : %NINJA%

rem ------------------------------------------------------------- detect MSVC
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
)
if defined VSINSTALL if exist "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS (
    echo [ui] BUILD FAILED: Visual Studio C++ toolset not found
    exit /b 1
)
echo [ui] vcvars  : %VCVARS%

call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ui] BUILD FAILED: vcvars64.bat failed
    exit /b 1
)

rem ------------------------------------------------------------- configure+build
if not exist "%OUTBASE%" mkdir "%OUTBASE%"

set "GEN="
if defined NINJA set "GEN=-G Ninja -DCMAKE_MAKE_PROGRAM=%NINJA%"

"%CMAKE%" -S "%UI%" -B "%OUTBASE%" %GEN% -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_ROOT%" >"%OUTBASE%\configure.log" 2>&1
if errorlevel 1 (
    echo [ui] BUILD FAILED: CMake configure failed
    echo [ui] See %OUTBASE%\configure.log
    type "%OUTBASE%\configure.log"
    exit /b 1
)

"%CMAKE%" --build "%OUTBASE%" --config Release >"%OUTBASE%\build.log" 2>&1
if errorlevel 1 (
    echo [ui] BUILD FAILED: compile failed
    echo [ui] See %OUTBASE%\build.log
    type "%OUTBASE%\build.log"
    exit /b 1
)

set "EXE=%OUTBASE%\bin\BeatWeaver.exe"
if not exist "%EXE%" (
    echo [ui] BUILD FAILED: exe not generated
    exit /b 1
)

copy /y "%EXE%" "%CD%\BeatWeaver.exe" >nul

rem ------------------------------------------------- deploy Qt runtime
set "WDEPLOY=%QT_ROOT%\bin\windeployqt.exe"
if exist "%WDEPLOY%" (
    "%WDEPLOY%" --release --no-translations --no-system-d3d-compiler --no-opengl-sw "%CD%\BeatWeaver.exe" >"%OUTBASE%\deploy.log" 2>&1
    if errorlevel 1 (
        echo [ui] WARN: windeployqt failed, exe may need Qt bin in PATH
    ) else (
        echo [ui] Qt runtime deployed
    )
) else (
    echo [ui] WARN: windeployqt.exe not found, Qt bin must be in PATH
)

echo [ui] BUILD OK -^> %CD%\BeatWeaver.exe
exit /b 0
