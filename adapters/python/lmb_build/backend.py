"""PEP 517 build backend for the loupemediabox wheel (standard library only).

The wheel holds the Python package plus the prebuilt core library (built by CMake). The
library is taken from the config setting / environment variable LMB_CORE_LIBRARY, else from
the newest release build of the source tree (build/*release*/bin, then any build/*/bin
without a sanitizer). A .dll gives a win_amd64 wheel. A .so that needs only the C library
(CMake option LMB_STATIC_CXX_RUNTIME) gives a manylinux_2_<glibc>_<machine> wheel, which
PyPI accepts; one that needs the system's libstdc++ a linux_<machine> wheel (local use).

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
    # a re-release with only the packaging changed: LMB_PACKAGE_VERSION=1.0.0.post1
    if os.environ.get("LMB_PACKAGE_VERSION"):
        return os.environ["LMB_PACKAGE_VERSION"]
    cmake = REPO / "CMakeLists.txt"
    if cmake.is_file():
        m = re.search(r"project\(\s*LoupeMediaBox\s+VERSION\s+([0-9.]+)", cmake.read_text(encoding="utf-8"))
        if m:
            return m.group(1)
    info = HERE / "PKG-INFO"  # (an unpacked sdist)
    if info.is_file():
        m = re.search(r"^Version: (\S+)$", info.read_text(encoding="utf-8"), re.M)
        if m:
            return m.group(1)
    return "0.0.0"


def top_file(name):
    """LICENSE / NOTICE from the repository, or from an unpacked sdist."""
    for path in (REPO / name, HERE / name):
        if path.is_file():
            return path
    return None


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
    data = lib.read_bytes()
    glibc = [int(m) for m in re.findall(rb"GLIBC_2\.(\d+)", data)]
    if glibc and b"libstdc++.so" not in data:
        return f"manylinux_2_{max(glibc)}_{platform.machine()}"
    return "linux_" + platform.machine()


def metadata():
    readme = HERE / "README.md"
    description = readme.read_text(encoding="utf-8") if readme.is_file() else ""
    return "\n".join([
        "Metadata-Version: 2.1",
        f"Name: {NAME}",
        f"Version: {version()}",
        "Summary: A picture box for images, video and audio: zoom, pan, layers, a media player (PySide6, Tkinter)",
        "Author: Kurii",
        "License: Apache-2.0",
        "Project-URL: Homepage, https://github.com/BP-Kurii/LoupeMediaBox",
        "Project-URL: Documentation, https://github.com/BP-Kurii/LoupeMediaBox/blob/main/manual/README.md",
        "Project-URL: Changelog, https://github.com/BP-Kurii/LoupeMediaBox/blob/main/CHANGELOG.md",
        "Keywords: image viewer,video player,zoom,layers,widget,pyside6,tkinter",
        "Classifier: Development Status :: 5 - Production/Stable",
        "Classifier: Intended Audience :: Developers",
        "Classifier: License :: OSI Approved :: Apache Software License",
        "Classifier: Operating System :: POSIX :: Linux",
        "Classifier: Operating System :: Microsoft :: Windows",
        "Classifier: Programming Language :: Python :: 3",
        "Classifier: Topic :: Multimedia :: Graphics :: Viewers",
        "Classifier: Topic :: Multimedia :: Video :: Display",
        "Classifier: Topic :: Software Development :: Widget Sets",
        "Requires-Python: >=3.9",
        "Provides-Extra: qt",
        "Requires-Dist: PySide6>=6.4; extra == \"qt\"",
        "Description-Content-Type: text/markdown",
        "",
        description,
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
    for name in ("LICENSE", "NOTICE"):
        if top_file(name):
            files.append((f"{info}/{name}", top_file(name).read_bytes()))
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
        for path in [*package_files(), *sorted((HERE / "lmb_build").glob("*.py")), HERE / "pyproject.toml", HERE / "README.md"]:
            t.add(path, arcname=f"{dist}/{path.relative_to(HERE).as_posix()}")
        for name in ("LICENSE", "NOTICE"):
            if top_file(name):
                t.add(top_file(name), arcname=f"{dist}/{name}")
        data = metadata().encode()
        ti = tarfile.TarInfo(f"{dist}/PKG-INFO")
        ti.size = len(data)
        t.addfile(ti, io.BytesIO(data))
    return out.name


def get_requires_for_build_wheel(config_settings=None):
    return []


def get_requires_for_build_sdist(config_settings=None):
    return []
