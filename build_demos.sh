#!/usr/bin/env bash
# Builds the demo applications (demo/<cpp|python|dotnet>/<app>/) and fills their bin/ folders:
#   C++    Qt6 demos for Linux (build/linux-release), Win32 demos with MinGW if installed (build/windows-cross)
#   Python the loupemediabox package with the core library into demo/python/<app>/bin
#   .NET   Avalonia (Linux + Windows), WPF/WinForms (Windows; needs Microsoft's SDK in ~/.dotnet)
# Usage: ./build_demos.sh            (JOBS=n sets the parallel compile jobs)
set -euo pipefail
cd "$(dirname "$0")"
JOBS=${JOBS:-$(( $(nproc) > 4 ? 4 : $(nproc) ))}

# the targets this build has (Qt6 / MinGW may be missing)
targets() { cmake --build "$1" --target help 2>/dev/null | grep -oE "^[^:]+: (phony|PHONY)" | cut -d: -f1 | grep -E "^($2)$" || true; }

echo "== Linux (Qt6 demos)"
cmake --preset linux-release > /dev/null
linux=$(targets build/linux-release "lmb_core|lmb_qt6|lmb_demo_[a-z]+_qt6")
if [ -n "$linux" ]; then
    cmake --build build/linux-release -j "$JOBS" --target $linux
else
    echo "   (nothing to build: Qt6 not found?)"
fi

if command -v x86_64-w64-mingw32-g++ > /dev/null; then
    echo "== Windows cross build (Win32 demos, MinGW)"
    cmake --preset windows-cross > /dev/null
    win=$(targets build/windows-cross "lmb_core|lmb_win32|lmb_demo_[a-z]+_win32")
    [ -n "$win" ] && cmake --build build/windows-cross -j "$JOBS" --target $win
else
    echo "== (no MinGW-w64: the Win32 demos are skipped)"
fi

echo "== bin/ folders (C++, Python, .NET publish)"
python3 tools/demos/stage.py

cat <<'TXT'

Start for example:
  demo/cpp/mediaplayer/bin/linux-qt6/lmb_demo_mediaplayer_qt6 video.mp4
  demo/cpp/imageeditor/bin/linux-qt6/lmb_demo_imageeditor_qt6 picture.jpg
  demo/cpp/mask_paint/bin/linux-qt6/lmb_demo_maskpaint_qt6 picture.jpg
  python3 demo/python/imageeditor/qt/imageeditor_qt.py        (needs PySide6; tk/ needs only Tkinter)
  demo/dotnet/mask_paint/bin/linux-avalonia/lmb_demo_maskpaint_avalonia
TXT
