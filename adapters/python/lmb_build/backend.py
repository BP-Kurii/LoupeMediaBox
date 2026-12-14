"""PEP 517 build backend for the loupemediabox wheel (standard library only).

The wheel holds the Python package plus the prebuilt core library (built by CMake). The
library is taken from the config setting / environment variable LMB_CORE_LIBRARY, else from
the newest release build of the source tree (build/*release*/bin, then any build/*/bin
without a sanitizer). A .so gives a linux_<machine> wheel, a .dll a win_amd64 one.

    pip wheel adapters/python                     (pip runs this backend)
    python3 tools/python/build_wheel.py --lib build/windows-cross/bin/liblmb_core.dll
"""
import base64
import hashlib
import io
import os
import platform
import re
import tarfile
import time
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent      # adapters/python
REPO = HERE.parent.parent
PACKAGE = HERE / "loupemediabox"
NAME = "loupemediabox"


def version():
    text = (REPO / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(\s*LoupeMediaBox\s+VERSION\s+([0-9.]+)", text)
    return m.group(1) if m else "0.0.0"


def find_library(setting=None):
    explicit = setting or os.environ.get("LMB_CORE_LIBRARY")
    if explicit:
        path = Path(explicit)
        if not path.is_file():
            raise FileNotFoundError(f"LMB_CORE_LIBRARY: {path} not found")
        return path
    names = ("liblmb_core.so", "liblmb_core.dll", "lmb_core.dll", "liblmb_core.dylib")
    builds = [p for p in (REPO / "build").glob("*/bin/*") if p.name in names and p.is_file()]
    clean = [p for p in builds if not re.search(r"asan|tsan|msan|ubsan", p.parts[-3])]
    release = [p for p in clean if "release" in p.parts[-3]]
    for pool in (release, clean):
        if pool:
            return max(pool, key=lambda p: p.stat().st_mtime)
    raise FileNotFoundError("no built core library: build it with CMake, or set LMB_CORE_LIBRARY")


def platform_tag(lib):
    if lib.suffix == ".dll":
        return "win_amd64"
    if lib.suffix == ".dylib":
        return "macosx_11_0_" + platform.machine()
    return "linux_" + platform.machine()


def metadata():
    return "\n".join([
        "Metadata-Version: 2.1",
        f"Name: {NAME}",
        f"Version: {version()}",
        "Summary: LoupeMediaBox: images, video and audio with zoom, layers and a control panel (ctypes binding)",
        "Requires-Python: >=3.9",
        "Provides-Extra: qt",
        "Requires-Dist: PySide6>=6.2; extra == \"qt\"",
        "License: Apache-2.0",
        "",
        "The core is a C++ library loaded with ctypes; the Qt widget (loupemediabox.qt) needs PySide6,",
        "the Tk widget (loupemediabox.tk) only Tkinter.",
        "",
    ])


def _record_line(name, data):
    digest = base64.urlsafe_b64encode(hashlib.sha256(data).digest()).rstrip(b"=").decode()
    return f"{name},sha256={digest},{len(data)}"


def package_files():
    for path in sorted(PACKAGE.rglob("*")):
        if path.is_file() and "__pycache__" not in path.parts and path.suffix in (".py", ".pyi", ".typed", ".png"):
            yield path


def build_wheel(wheel_directory, config_settings=None, metadata_directory=None):
    lib = find_library((config_settings or {}).get("lmb-core-library"))
    tag = f"py3-none-{platform_tag(lib)}"
    dist = f"{NAME}-{version()}"
    wheel_name = f"{dist}-{tag}.whl"
    files = []
    for path in package_files():
        files.append((f"{NAME}/{path.relative_to(PACKAGE).as_posix()}", path.read_bytes()))
    files.append((f"{NAME}/{lib.name}", lib.read_bytes()))  # _native.py looks next to the package first
    info = f"{dist}.dist-info"
    files.append((f"{info}/METADATA", metadata().encode()))
    files.append((f"{info}/WHEEL", f"Wheel-Version: 1.0\nGenerator: lmb_build\nRoot-Is-Purelib: false\nTag: {tag}\n".encode()))
    files.append((f"{info}/top_level.txt", f"{NAME}\n".encode()))
    record = [_record_line(n, d) for n, d in files] + [f"{info}/RECORD,,"]
    files.append((f"{info}/RECORD", ("\n".join(record) + "\n").encode()))
    out = Path(wheel_directory) / wheel_name
    out.parent.mkdir(parents=True, exist_ok=True)
    stamp = time.localtime(1767225600)[:6]  # a fixed date: the same input gives the same wheel
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files:
            zi = zipfile.ZipInfo(name, stamp)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = (0o755 if name.endswith((".so", ".dll", ".dylib")) else 0o644) << 16
            z.writestr(zi, data)
    return wheel_name


def build_sdist(sdist_directory, config_settings=None):
    """The Python sources only (the core library is built with CMake from the repository)."""
    dist = f"{NAME}-{version()}"
    out = Path(sdist_directory) / f"{dist}.tar.gz"
    with tarfile.open(out, "w:gz") as t:
        for path in [*package_files(), *sorted((HERE / "lmb_build").glob("*.py")), HERE / "pyproject.toml"]:
            t.add(path, arcname=f"{dist}/{path.relative_to(HERE).as_posix()}")
        data = metadata().encode()
        ti = tarfile.TarInfo(f"{dist}/PKG-INFO")
        ti.size = len(data)
        t.addfile(ti, io.BytesIO(data))
    return out.name


def get_requires_for_build_wheel(config_settings=None):
    return []


def get_requires_for_build_sdist(config_settings=None):
    return []
