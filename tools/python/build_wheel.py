#!/usr/bin/env python3
"""Builds the loupemediabox wheel (dist/ by default) with the in-tree backend.

    python3 tools/python/build_wheel.py [--lib path/to/liblmb_core.so|.dll] [--out dist]
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "adapters" / "python"))
from lmb_build import backend  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lib", help="the core library (default: the newest release build)")
    ap.add_argument("--out", default=str(ROOT / "dist"))
    args = ap.parse_args()
    name = backend.build_wheel(args.out, {"lmb-core-library": args.lib} if args.lib else None)
    print(Path(args.out) / name)


if __name__ == "__main__":
    main()
