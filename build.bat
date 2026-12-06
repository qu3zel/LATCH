@echo off
rem ==========================================================================
rem  LATCH - single command build (MSVC cl.exe or MinGW-w64 g++)
rem    build.bat            -> Release build into build\LATCH.exe
rem    build.bat test       -> build + run --selftest
rem ==========================================================================
setlocal EnableDelayedExpansion
cd /d "%~dp0"
if not exist build mkdir build

set SOURCES=src\main.cpp src\core\json.cpp src\core\lock_scanner.cpp src\core\unlock_actions.cpp src\core\selftest.cpp src\ui\d2d_renderer.cpp src\ui\themed_dialogs.cpp src\ui\main_window.cpp
set LIBS_BASE=d2d1 dwrite dwmapi windowscodecs ole32 oleaut32 shell32 shlwapi uuid user32 gdi32 advapi32 rstrtmgr psapi

where cl >nul 2>nul
if %errorlevel%==0 goto :msvc
where g++ >nul 2>nul
if %errorlevel%==0 goto :mingw
echo [LATCH] Neither cl.exe nor g++ found. Open Developer Command Prompt or add MinGW-w64 to PATH.
exit /b 1

:msvc
echo [LATCH] Building with MSVC...
set MSLIBS=
for %%L in (%LIBS_BASE%) do set MSLIBS=!MSLIBS! %%L.lib
rc /nologo /fo build\app.res res\app.rc || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /W3 /DUNICODE /D_UNICODE /Fobuild\ /Fe:build\LATCH.exe %SOURCES% build\app.res /link /SUBSYSTEM:WINDOWS /MANIFEST:NO %MSLIBS% || exit /b 1
goto :done

:mingw
echo [LATCH] Building with MinGW-w64 g++...
set GLIBS=
for %%L in (%LIBS_BASE%) do set GLIBS=!GLIBS! -l%%L
windres -i res\icon.rc -o build\icon_res.o -O coff || exit /b 1
g++ -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -municode -mwindows -DUNICODE -D_UNICODE -static -s -o build\LATCH.exe %SOURCES% build\icon_res.o %GLIBS% || exit /b 1
goto :done

:done
for %%F in (build\LATCH.exe) do echo [LATCH] Success: build\LATCH.exe (%%~zF bytes)
if /i "%~1"=="test" (
    echo [LATCH] Running self-test...
    start "" /wait build\LATCH.exe --selftest build
    set RC=!errorlevel!
    type build\selftest_report.txt
    exit /b !RC!
)
exit /b 0
