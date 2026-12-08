#!/usr/bin/env python3
"""Fills the bin/ folder of every demo application:
demo/<language>/<app>/bin/<platform>/ gets a release build of the demo plus the core
library and the adapter it needs, ready to run from there:

  C++     the executable and the lmb libraries (Linux: RPATH $ORIGIN; Windows with Qt:
          windeployqt adds Qt's DLLs when it is on PATH)
  Python  demo/python/<app>/bin/: the loupemediabox package with the core library inside
  .NET    `dotnet publish` (framework-dependent) plus the core library

It takes what is built (build_demos.sh / build_demos.bat build first):
  build/linux-release/bin          Linux: Qt6 demos             -> bin/linux-qt6
  build/windows-cross/bin          MinGW cross build: Win32     -> bin/windows-win32
  build/windows-msvc/bin/Release   MSVC on Windows: Win32, Qt6  -> bin/windows-win32, bin/windows-qt6
WPF/WinForms need an SDK with the Windows Desktop SDK (Windows, or ~/.dotnet on Linux).

Run: python3 tools/demos/stage.py [--list] [--no-dotnet]
"""
import glob
import os
import shutil
import stat
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WINDOWS = os.name == "nt"

APPS = {  # demo folder name -> executable base name
    "mediaplayer": "lmb_demo_mediaplayer",
    "imageeditor": "lmb_demo_imageeditor",
    "mask_paint": "lmb_demo_maskpaint",
}
# (build dir, toolkit, platform folder, executable suffix, libraries)
CPP_BUILDS = [
    ("build/linux-release/bin", "qt6", "linux-qt6", "", ["liblmb_core.so*", "liblmb_qt6.so*"]),
    ("build/windows-cross/bin", "win32", "windows-win32", ".exe", ["*.dll"]),
    ("build/windows-msvc/bin/Release", "win32", "windows-win32", ".exe", ["lmb_core.dll", "lmb_win32.dll", "*.dll"]),
    ("build/windows-msvc/bin/Release", "qt6", "windows-qt6", ".exe", ["lmb_core.dll", "lmb_qt6.dll"]),
]
DOTNET_TOOLKITS = [("avalonia", "linux-x64"), ("avalonia", "win-x64"), ("wpf", "win-x64"), ("winforms", "win-x64")]


def copy(src, dst_dir):
    os.makedirs(dst_dir, exist_ok=True)
    dst = os.path.join(dst_dir, os.path.basename(src))
    if os.path.islink(src) and not WINDOWS:
        if os.path.lexists(dst):
            os.remove(dst)
        os.symlink(os.readlink(src), dst)
    else:
        shutil.copy2(src, dst)
    return dst


def core_library(prefer_windows):
    """The core library to put next to Python / .NET demos."""
    if prefer_windows:
        for d in ("build/windows-msvc/bin/Release", "build/windows-cross/bin"):
            for name in ("lmb_core.dll", "liblmb_core.dll"):
                p = os.path.join(ROOT, d, name)
                if os.path.exists(p):
                    return [p]
        return []
    return sorted(glob.glob(os.path.join(ROOT, "build/linux-release/bin/liblmb_core.so*")))


def stage_cpp(listing):
    done = []
    for build, toolkit, platform, suffix, libs in CPP_BUILDS:
        bdir = os.path.join(ROOT, build)
        for app, exe in APPS.items():
            src = os.path.join(bdir, f"{exe}_{toolkit}{suffix}")
            if not os.path.exists(src):
                continue
            out = os.path.join(ROOT, "demo", "cpp", app, "bin", platform)
            done.append(out)
            if listing:
                continue
            os.chmod(copy(src, out), os.stat(src).st_mode | stat.S_IXUSR)
            for pat in libs:
                for p in glob.glob(os.path.join(bdir, pat)):
                    copy(p, out)
            if toolkit == "qt6" and suffix == ".exe" and shutil.which("windeployqt"):  # Qt's DLLs and plugins
                subprocess.run(["windeployqt", "--release", "--no-translations", os.path.join(out, os.path.basename(src))],
                               capture_output=True)
    return done


def stage_python(listing):
    done = []
    libs = core_library(WINDOWS)
    for app in APPS:
        src = os.path.join(ROOT, "demo", "python", app)
        if not os.path.isdir(src) or not libs:
            continue
        out = os.path.join(src, "bin")
        done.append(out)
        if listing:
            continue
        pkg = os.path.join(out, "loupemediabox")
        if os.path.isdir(pkg):
            shutil.rmtree(pkg)
        shutil.copytree(os.path.join(ROOT, "adapters", "python", "loupemediabox"), pkg,
                        ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
        for lib in libs:
            copy(lib, pkg)  # (the package finds the library next to itself)
    return done


def dotnet_for(toolkit):
    """WPF/WinForms need the Windows Desktop SDK: on Linux Microsoft's SDK in ~/.dotnet."""
    if toolkit in ("wpf", "winforms") and not WINDOWS:
        p = os.path.expanduser("~/.dotnet/dotnet")
        return p if os.path.exists(p) else None
    return shutil.which("dotnet")


def stage_dotnet(listing):
    done = []
    for app in APPS:
        for toolkit, rid in DOTNET_TOOLKITS:
            project = os.path.join(ROOT, "demo", "dotnet", app, toolkit)
            dotnet = dotnet_for(toolkit)
            lib = core_library(rid.startswith("win"))
            if not os.path.isdir(project) or not dotnet or not lib:
                continue
            platform = ("windows-" if rid.startswith("win") else "linux-") + toolkit
            out = os.path.join(ROOT, "demo", "dotnet", app, "bin", platform)
            done.append(out)
            if listing:
                continue
            r = subprocess.run([dotnet, "publish", project, "-c", "Release", "-r", rid, "--self-contained", "false", "-o", out,
                                "-p:EnableWindowsTargeting=true", "--nologo"], capture_output=True, text=True,
                               env=dict(os.environ, DOTNET_CLI_TELEMETRY_OPTOUT="1", DOTNET_NOLOGO="1"))
            if r.returncode != 0:
                print(f"dotnet publish failed: {app} {toolkit} {rid}\n{r.stdout[-1500:]}{r.stderr[-1500:]}")
                done.pop()
                continue
            for p in lib:
                copy(p, out)  # (NativeLoader looks next to the application)
    return done


def main():
    listing = "--list" in sys.argv
    done = stage_cpp(listing) + stage_python(listing)
    if "--no-dotnet" not in sys.argv:
        done += stage_dotnet(listing)
    for d in done:
        print(("would fill " if listing else "filled ") + os.path.relpath(d, ROOT))
    if not done:
        print("nothing to stage: build first (build_demos.sh / build_demos.bat)")


if __name__ == "__main__":
    main()
