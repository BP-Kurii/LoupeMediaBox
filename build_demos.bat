@echo off
rem Builds the demo applications (demo\<cpp|python|dotnet>\<app>\) on Windows and fills their bin\ folders:
rem   C++    Win32 demos and, with Qt6, the Qt6 demos (Visual Studio 2022 or newer, build\windows-msvc)
rem   Python the loupemediabox package with the core library into demo\python\<app>\bin
rem   .NET   Avalonia, WPF and WinForms (dotnet publish)
rem Needs: CMake, Visual Studio 2022 or newer (C++), Python 3, the .NET 8 SDK.
rem Qt6 (optional): set QT_DIR to Qt's folder, e.g.  set QT_DIR=C:\Qt\6.8.0\msvc2022_64
setlocal
cd /d "%~dp0"

where cmake >nul 2>nul || (echo CMake was not found & exit /b 1)
set QTARGS=
if defined QT_DIR (
    set "QTARGS=-DCMAKE_PREFIX_PATH=%QT_DIR%"
    set "PATH=%QT_DIR%\bin;%PATH%"
)

echo == C++ (Visual Studio)
rem (no tests here: only the libraries, adapters and demos; a compiler warning doesn't stop them)
cmake --preset windows-msvc -DLMB_BUILD_TESTS=OFF -DLMB_WARNINGS_AS_ERRORS=OFF %QTARGS% || exit /b 1
cmake --build build\windows-msvc --config Release --parallel || exit /b 1

echo == bin\ folders (C++, Python, .NET publish)
set PY=python
where py >nul 2>nul && set "PY=py -3"
%PY% tools\demos\stage.py || exit /b 1

echo.
echo Start for example:
echo   demo\cpp\mediaplayer\bin\windows-win32\lmb_demo_mediaplayer_win32.exe video.mp4
echo   demo\cpp\imageeditor\bin\windows-qt6\lmb_demo_imageeditor_qt6.exe picture.jpg   (with Qt6)
echo   demo\dotnet\mask_paint\bin\windows-wpf\lmb_demo_maskpaint_wpf.exe picture.jpg
echo   py -3 demo\python\imageeditor\qt\imageeditor_qt.py   (needs PySide6; tk\ needs only Tkinter)
echo Videos need FFmpeg (the shared build) on PATH.
endlocal
