#!/usr/bin/env python3
"""Packs the .NET packages into dist/nuget/: Kurii.LoupeMediaBox (assembly LoupeMediaBox.Core,
with the native library for win-x64 and linux-x64), Kurii.LoupeMediaBox.Wpf, .WinForms and
.Avalonia, each with a .snupkg symbol package. Then checks what went in. (The package IDs
carry the author's prefix: nuget.org reserves the prefix "Loupe" for another vendor.)

    python3 tools/dotnet/pack_nuget.py [--win path/to/lmb_core.dll] [--linux path/to/liblmb_core.so]
                                       [--repository-url https://github.com/<owner>/<repo>]

Needs the core library built for both platforms first (defaults: build/windows-msvc/bin/Release/
lmb_core.dll, else build/windows-cross/bin/liblmb_core.dll; build/linux-release/bin/liblmb_core.so)
and a .NET 8 SDK with the Windows Desktop targets (Microsoft's SDK; the Ubuntu package lacks
them). --repository-url turns on Source Link (only for a public repository).
"""
import argparse
import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PROJECTS = ["Core", "Wpf", "WinForms", "Avalonia"]
PACKAGE_IDS = {"Core": "Kurii.LoupeMediaBox", "Wpf": "Kurii.LoupeMediaBox.Wpf",
               "WinForms": "Kurii.LoupeMediaBox.WinForms", "Avalonia": "Kurii.LoupeMediaBox.Avalonia"}


def dotnet():
    home = os.path.join(os.path.expanduser("~"), ".dotnet", "dotnet")
    return home if os.path.exists(home) else (shutil.which("dotnet") or "dotnet")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--win")
    ap.add_argument("--linux")
    ap.add_argument("--repository-url")
    ap.add_argument("--out", default=os.path.join(ROOT, "dist", "nuget"))
    args = ap.parse_args()
    props = ["-p:ContinuousIntegrationBuild=true"]
    if args.win:
        props.append("-p:LmbNativeWinX64=" + os.path.abspath(args.win))
    if args.linux:
        props.append("-p:LmbNativeLinuxX64=" + os.path.abspath(args.linux))
    if args.repository_url:
        props.append("-p:LmbRepositoryUrl=" + args.repository_url)
    os.makedirs(args.out, exist_ok=True)
    for name in PROJECTS:
        project = os.path.join(ROOT, "adapters", "dotnet", "LoupeMediaBox." + name)
        rc = subprocess.run([dotnet(), "pack", project, "-c", "Release", "-o", args.out, "--nologo"] + props).returncode
        if rc != 0:
            print("packing LoupeMediaBox.%s failed" % name)
            return rc
    # what must be inside
    with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as f:
        version = next(line.split()[1] for line in f if line.strip().startswith("VERSION "))
    want = {
        "Core": ["lib/net8.0/LoupeMediaBox.Core.dll", "lib/net8.0/LoupeMediaBox.Core.xml",
                 "runtimes/win-x64/native/lmb_core.dll", "runtimes/linux-x64/native/liblmb_core.so", "README.md", "NOTICE"],
        "Wpf": ["lib/net8.0-windows7.0/LoupeMediaBox.Wpf.dll", "NOTICE"],
        "WinForms": ["lib/net8.0-windows7.0/LoupeMediaBox.WinForms.dll", "NOTICE"],
        "Avalonia": ["lib/net8.0/LoupeMediaBox.Avalonia.dll", "NOTICE"],
    }
    ok = True
    for name, files in want.items():
        path = os.path.join(args.out, "%s.%s.nupkg" % (PACKAGE_IDS[name], version))
        if not os.path.exists(path):
            print("missing:", path, "(the .NET version differs from CMakeLists.txt's?)")
            ok = False
            continue
        with zipfile.ZipFile(path) as z:
            names = set(z.namelist())
            for f in files:
                if f not in names:
                    print("%s lacks %s" % (os.path.basename(path), f))
                    ok = False
            for n in names:
                if n.endswith(".dll") and "runtimes/" not in n and ROOT.encode() in z.read(n):
                    print("%s: %s contains a local path" % (os.path.basename(path), n))
                    ok = False
        print("ok" if ok else "PROBLEMS", os.path.relpath(path, ROOT))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
