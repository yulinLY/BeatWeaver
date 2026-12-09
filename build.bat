@echo off
rem ===========================================================================
rem  BeatWeaver build script
rem  Primary : MSVC Release x64 (cl /W4 /utf-8, zero warning zero error)
rem  Fallback: clang++ / g++ (-Wall -Wextra)
rem  Output  : <project root>\BeatWeaverCLI.exe
rem ===========================================================================
setlocal
cd /d "%~dp0"
set "ROOT=%CD%"
set "OUT=%ROOT%\BeatWeaverCLI.exe"
if not exist "%ROOT%\misc\obj" mkdir "%ROOT%\misc\obj" >nul 2>&1

set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
)
if defined VSINSTALL if exist "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

if defined VCVARS goto build_msvc
goto build_gnu

rem ------------------------------------------------------------- MSVC x64
:build_msvc
echo [build] toolchain: MSVC Release x64
echo [build] vcvars  : "%VCVARS%"
call "%VCVARS%" >nul 2>&1
if errorlevel 1 goto build_gnu

del /q "%OUT%" >nul 2>&1
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Ithird_party src\main.cpp /Fe:"%OUT%" /Fo"%ROOT%\misc\obj\\"
if errorlevel 1 goto fail
if not exist "%OUT%" goto fail
echo [build] BUILD OK -^> %OUT%

rem ---- 开发期工具：谱面几何度量（失败不影响主程序）----
if exist "%ROOT%\tools\chartmetrics.cpp" (
    echo [build] building tools\chartmetrics.exe ...
    cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Ithird_party tools\chartmetrics.cpp /Fe:"%ROOT%\tools\chartmetrics.exe" /Fo"%ROOT%\misc\obj\\"
    if errorlevel 1 (
        echo [build] WARN: tools\chartmetrics.exe failed, main binary is OK
    ) else (
        echo [build] tools OK -^> %ROOT%\tools\chartmetrics.exe
    )
)
exit /b 0

rem --------------------------------------------------------- clang++ / g++
:build_gnu
set "CXX="
where clang++.exe >nul 2>&1 && set "CXX=clang++.exe"
if not defined CXX where g++.exe >nul 2>&1 && set "CXX=g++.exe"
if not defined CXX if exist "C:\msys64\ucrt64\bin\clang++.exe" set "CXX=C:\msys64\ucrt64\bin\clang++.exe"
if not defined CXX if exist "C:\msys64\ucrt64\bin\g++.exe" set "CXX=C:\msys64\ucrt64\bin\g++.exe"

if not defined CXX (
    echo [build] BUILD FAILED: no cl.exe / clang++ / g++ found.
    echo [build] Install Visual Studio C++ workload or MSYS2 UCRT64 toolchain.
    exit /b 1
)

echo [build] toolchain: %CXX%
del /q "%OUT%" >nul 2>&1
"%CXX%" -std=c++17 -O2 -Wall -Wextra -Isrc -Ithird_party src\main.cpp -o "%OUT%" -static -pthread
if errorlevel 1 goto fail
if not exist "%OUT%" goto fail
echo [build] BUILD OK -^> %OUT%
exit /b 0

:fail
echo [build] BUILD FAILED
exit /b 1
