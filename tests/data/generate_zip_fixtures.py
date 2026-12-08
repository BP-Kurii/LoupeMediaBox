#!/usr/bin/env python3
"""ZIP fixtures written by Python's zipfile (stdlib only), read by tests/test_zip.cpp."""
import os
import zipfile

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "zip")
TEXT = ("LoupeMediaBox " * 200).encode()
BLOB = bytes((i * 37 + 11) % 256 for i in range(5000))


def write(name, **kw):
    path = os.path.join(HERE, name)
    with zipfile.ZipFile(path, "w", **kw) as z:
        z.writestr(zipfile.ZipInfo("stored.bin", (2026, 11, 24, 12, 0, 0)), BLOB, compress_type=zipfile.ZIP_STORED)
        z.writestr(zipfile.ZipInfo("dir/deflated.txt", (2026, 11, 24, 12, 0, 0)), TEXT, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr(zipfile.ZipInfo("Größe ü.txt", (2026, 11, 24, 12, 0, 0)), "äöü".encode(), compress_type=zipfile.ZIP_DEFLATED)
        z.writestr(zipfile.ZipInfo("empty", (2026, 11, 24, 12, 0, 0)), b"")
        z.comment = b"a comment at the end"


if __name__ == "__main__":
    os.makedirs(HERE, exist_ok=True)
    write("python.zip")
    # zip64 records even for small entries (force_zip64 in the per-file open)
    path = os.path.join(HERE, "python_zip64.zip")
    with zipfile.ZipFile(path, "w", allowZip64=True) as z:
        with z.open(zipfile.ZipInfo("dir/deflated.txt", (2026, 11, 24, 12, 0, 0)), "w", force_zip64=True) as f:
            f.write(TEXT)
    print("wrote", HERE)
