@echo off
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"

rem ===========================================================================
rem  BeatWeaver build script
rem  - auto-detects compiler: MSYS2 UCRT64 clang++ > clang++ in PATH >
rem    g++ in PATH > MSYS2 UCRT64 g++ > MSVC cl
rem  - no manual environment setup required
rem  - output: <project root>\bw.exe
rem ===========================================================================

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"

echo [build] project root : %ROOT%
echo [build] detecting compiler...

set "CXX="
set "CXXNAME="
set "TOOLPATH="
set "IS_MSVC=0"

rem --- 1) MSYS2 UCRT64 clang++ (preferred) ---
if exist "%MSYS2_ROOT%\ucrt64\bin\clang++.exe" (
    set "CXX=%MSYS2_ROOT%\ucrt64\bin\clang++.exe"
    set "CXXNAME=clang++ (MSYS2 UCRT64, MSYS2_ROOT)"
    set "TOOLPATH=%MSYS2_ROOT%\ucrt64\bin"
    set "IS_CLANG=1"
)
if not defined CXX if exist "D:\msys2\ucrt64\bin\clang++.exe" (
    set "CXX=D:\msys2\ucrt64\bin\clang++.exe"
    set "CXXNAME=clang++ (MSYS2 UCRT64, D:\msys2)"
    set "TOOLPATH=D:\msys2\ucrt64\bin"
    set "IS_CLANG=1"
)
if not defined CXX if exist "C:\msys64\ucrt64\bin\clang++.exe" (
    set "CXX=C:\msys64\ucrt64\bin\clang++.exe"
    set "CXXNAME=clang++ (MSYS2 UCRT64, C:\msys64)"
    set "TOOLPATH=C:\msys64\ucrt64\bin"
    set "IS_CLANG=1"
)

rem --- 2) clang++ from PATH ---
if not defined CXX (
    for /f "delims=" %%i in ('where clang++ 2^>nul') do (
        if not defined CXX (
            set "CXX=%%i"
            set "CXXNAME=clang++ (PATH)"
            set "IS_CLANG=1"
        )
    )
)

rem --- 3) g++ from PATH ---
if not defined CXX (
    for /f "delims=" %%i in ('where g++ 2^>nul') do (
        if not defined CXX (
            set "CXX=%%i"
            set "CXXNAME=g++ (PATH)"
        )
    )
)

rem --- 4) MSYS2 UCRT64 g++ ---
if not defined CXX if exist "D:\msys2\ucrt64\bin\g++.exe" (
    set "CXX=D:\msys2\ucrt64\bin\g++.exe"
    set "CXXNAME=g++ (MSYS2 UCRT64, D:\msys2)"
    set "TOOLPATH=D:\msys2\ucrt64\bin"
)
if not defined CXX if exist "C:\msys64\ucrt64\bin\g++.exe" (
    set "CXX=C:\msys64\ucrt64\bin\g++.exe"
    set "CXXNAME=g++ (MSYS2 UCRT64, C:\msys64)"
    set "TOOLPATH=C:\msys64\ucrt64\bin"
)

rem --- 5) MSVC cl ---
if not defined CXX (
    for /f "delims=" %%i in ('where cl 2^>nul') do (
        if not defined CXX (
            set "CXX=%%i"
            set "CXXNAME=cl.exe (MSVC)"
            set "IS_MSVC=1"
        )
    )
)

if not defined CXX (
    echo [build] ERROR: no C++ compiler found.
    echo [build] Install MSYS2 ^(ucrt64 toolchain^) or Visual Studio Build Tools.
    endlocal
    exit /b 1
)

if defined TOOLPATH set "PATH=%TOOLPATH%;%PATH%"

echo [build] compiler      : %CXXNAME%
echo [build] compiler path : %CXX%

if "%IS_MSVC%"=="1" goto build_msvc
goto build_gnu

:build_gnu
if "%IS_CLANG%"=="1" (
    rem clang++ links against GNU libstdc++ by default; its static archive triggers
    rem COFF "duplicate section" linker noise. Using libc++ static keeps the exe
    rem self-contained and warning-free.
    echo [build] command       : %CXX% -std=c++17 -O2 -Wall -Wextra -stdlib=libc++ -Isrc -Ithird_party src\main.cpp -o bw.exe -static
    echo [build] compiling, please wait ^(miniaudio implementation takes a while^)...
    "%CXX%" -std=c++17 -O2 -Wall -Wextra -stdlib=libc++ -I"%ROOT%\src" -I"%ROOT%\third_party" "%ROOT%\src\main.cpp" -o "%ROOT%\bw.exe" -static
    if errorlevel 1 (
        echo [build] libc++ static link failed, retrying with default C++ stdlib...
        "%CXX%" -std=c++17 -O2 -Wall -Wextra -I"%ROOT%\src" -I"%ROOT%\third_party" "%ROOT%\src\main.cpp" -o "%ROOT%\bw.exe" -static
        if errorlevel 1 goto build_failed
    )
    goto build_done
)

echo [build] command       : %CXX% -std=c++17 -O2 -Wall -Wextra -Isrc -Ithird_party src\main.cpp -o bw.exe -static
echo [build] compiling, please wait ^(miniaudio implementation takes a while^)...
"%CXX%" -std=c++17 -O2 -Wall -Wextra -I"%ROOT%\src" -I"%ROOT%\third_party" "%ROOT%\src\main.cpp" -o "%ROOT%\bw.exe" -static
if errorlevel 1 goto build_failed
goto build_done

:build_msvc
if not exist "%ROOT%\misc" mkdir "%ROOT%\misc"
echo [build] command       : cl /nologo /std:c++17 /O2 /EHsc /Isrc /Ithird_party src\main.cpp /Fe:bw.exe /Fo:misc\
echo [build] compiling, please wait ^(miniaudio implementation takes a while^)...
cl /nologo /std:c++17 /O2 /EHsc /D_CRT_SECURE_NO_WARNINGS /I"%ROOT%\src" /I"%ROOT%\third_party" "%ROOT%\src\main.cpp" /Fe:"%ROOT%\bw.exe" /Fo:"%ROOT%\misc\\"
if errorlevel 1 goto build_failed
goto build_done

:build_failed
echo.
echo [build] BUILD FAILED. See compiler output above.
endlocal
exit /b 1

:build_done
if not exist "%ROOT%\bw.exe" (
    echo [build] ERROR: bw.exe not produced.
    endlocal
    exit /b 1
)
echo.
echo [build] BUILD OK -^> %ROOT%\bw.exe
endlocal
exit /b 0
