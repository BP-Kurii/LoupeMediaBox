#!/usr/bin/env python3
"""CTest: builds the wheel with the given core library, installs it with pip into an empty
directory and uses it from there (no LMB_CORE_LIBRARY, outside the source tree).

    check_wheel.py <core library>
"""
import os
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "adapters" / "python"))
from lmb_build import backend  # noqa: E402

lib = Path(sys.argv[1])
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp).resolve()  # Windows: TEMP may be an 8.3 short path, module paths are long ones
    name = backend.build_wheel(tmp / "dist", {"lmb-core-library": str(lib)})
    wheel = tmp / "dist" / name
    with zipfile.ZipFile(wheel) as z:
        names = z.namelist()
        assert f"loupemediabox/{lib.name}" in names, names
        assert "loupemediabox/core.pyi" in names and "loupemediabox/py.typed" in names, names
        assert any(n.endswith("/RECORD") for n in names)
    site = tmp / "site"
    pip = subprocess.run([sys.executable, "-m", "pip", "--version"], capture_output=True)
    if pip.returncode == 0:  # pip checks the wheel (name, tags, RECORD)
        subprocess.run([sys.executable, "-m", "pip", "install", "--quiet", "--no-index", "--no-deps", "--target", str(site),
                        str(wheel)], check=True)
    else:
        zipfile.ZipFile(wheel).extractall(site)
    env = {k: v for k, v in os.environ.items() if k not in ("LMB_CORE_LIBRARY", "PYTHONPATH")}
    probe = f"""
import sys
sys.path.insert(0, {str(site)!r})
import loupemediabox as lmb, loupemediabox._native as n
assert lmb.__file__.startswith({str(site)!r}), lmb.__file__
assert str(n.lib._name).startswith({str(site)!r}), n.lib._name
box = lmb.LoupeMediaBox()
box.setViewportSize(4, 4)
box.layers.add().setImage(2, 2, bytes([10, 20, 30, 255]) * 4)
assert box.renderPpm() is not None
print("wheel OK:", {name!r})
"""
    subprocess.run([sys.executable, "-I", "-c", probe], check=True, env=env, cwd=str(tmp))
