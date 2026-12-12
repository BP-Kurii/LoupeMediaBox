"""python -m loupemediabox.designer [files.ui]: PySide6's Qt Designer with LoupeMediaBoxWidget."""
import os
import shutil
import subprocess
import sys

from . import plugin_dir


def main() -> int:
    env = dict(os.environ)
    dirs = [d for d in env.get("PYSIDE_DESIGNER_PLUGINS", "").split(os.pathsep) if d]
    env["PYSIDE_DESIGNER_PLUGINS"] = os.pathsep.join([plugin_dir(), *dirs])
    # the package's parent folder, so the register script finds it from a source tree too
    parent = os.path.dirname(os.path.dirname(plugin_dir()))
    env["PYTHONPATH"] = os.pathsep.join(p for p in (parent, env.get("PYTHONPATH", "")) if p)
    exe = shutil.which("pyside6-designer", path=os.pathsep.join([os.path.dirname(sys.executable), env.get("PATH", "")]))
    if not exe:
        print("pyside6-designer not found (pip install PySide6)", file=sys.stderr)
        return 1
    return subprocess.call([exe, *sys.argv[1:]], env=env)


if __name__ == "__main__":
    sys.exit(main())
