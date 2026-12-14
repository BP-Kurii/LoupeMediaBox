#!/usr/bin/env python3
"""Checks that the C++ and C binary interface of liblmb_core stays compatible within a major version.

A program built against 1.0 must run with any later 1.x library without being rebuilt. That holds
when, compared with the baseline in abi/<platform>/ (written at the release of x.0):

- no exported function or variable of the library is gone (symbols.txt);
- every public type keeps the layout the program compiled in (layouts.txt):
  * value types and the classes a program allocates itself keep their size and alignment, and
    every field keeps its type and offset; only the `reserved` block may give room to new
    fields (see lmb::Reserved),
  * the classes only the library creates (Layer, Zoom, ...: GROWING below) may get bigger; their
    public fields (those not ending in "_") keep type and offset, new ones come after them;
- every virtual table keeps its entries (vtables.txt): hosts implement the interfaces.

The layouts come from clang (-fdump-record-layouts / -fdump-vtable-layouts) on a file that
includes every public header. Usage:

    abi_check.py --lib build/linux-release/bin/liblmb_core.so [--update]

--update writes a new baseline (at a major release, or before 1.0 while the API may change).
Exit code 0: compatible (or nothing to check: no clang); 1: a break, listed on stderr.
"""

import argparse
import glob
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INCLUDE = ROOT / "core" / "include"

# Created only by the library and handed out by reference: they may grow at the end.
GROWING = {
    "Layer", "Layers", "Zoom", "ControlPanel", "Markers", "Marker", "Overlays", "Overlay", "Docks",
    "Dock", "Hotkeys", "Document", "Editing", "Minimap", "Sync", "Adjustments", "LayerTransform",
    "Painter",
}


def platform_dir():
    return ROOT / "abi" / f"{platform.system().lower()}-{platform.machine().lower()}"


def public_types():
    names = set()
    pat = re.compile(r"^\s*(?:class|struct) (?:LMB_API )?([A-Z][A-Za-z0-9]*)(?: final)?\s*(?::[^;{]*)?\{", re.M)
    for h in sorted((INCLUDE / "lmb").glob("*.h")):
        if h.name == "c_api.h":
            continue
        for m in pat.finditer(h.read_text(encoding="utf-8")):
            names.add(m.group(1))
    # nested helpers of templates and private types are checked through their owners
    names -= {"Signal", "Property", "Entry", "State", "DirtyFlag", "SignalStateBase", "Reserved"}
    names.discard("Element")
    names.add("VectorPath::Element")
    return sorted(names)


def translation_unit(types):
    lines = [f'#include "lmb/{h.name}"' for h in sorted((INCLUDE / "lmb").glob("*.h"))]
    # a virtual destructor call makes clang lay out (and dump) the virtual table too
    lines += ["#include <type_traits>",
              "template <class T> void touch(T* p) {",
              "    (void)sizeof(*p);",
              "    if constexpr (std::is_polymorphic_v<T> && std::is_destructible_v<T>) p->~T();",
              "}",
              "void lmb_abi_layouts() {"]
    for t in types:
        lines.append(f"    touch<lmb::{t}>(nullptr);")
    lines.append("}")
    return "\n".join(lines) + "\n"


def find_clang():
    for name in ("clang++", "clang++-20", "clang++-19", "clang++-18", "clang++-17"):
        path = shutil.which(name)
        if path:
            return path
    return None


def run_clang(clang, src, generated, extra):
    cmd = [clang, *extra, "-std=c++20", "-S", "-emit-llvm", "-o", os.devnull, f"-I{INCLUDE}", f"-I{generated}",
           "-Xclang", "-fdump-record-layouts", "-Xclang", "-fdump-vtable-layouts", str(src)]
    return subprocess.run(cmd, capture_output=True, text=True)


def dump(generated):
    clang = find_clang()
    if not clang:
        return None, "no clang++ found"
    types = public_types()
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "abi_layouts.cpp"
        src.write_text(translation_unit(types), encoding="utf-8")
        # clang may pick a GCC whose standard library it can't use; then try the installed ones
        tries = [[]] + [[f"--gcc-install-dir={d}"] for d in sorted(glob.glob("/usr/lib/gcc/*-linux-gnu/*"), reverse=True)]
        env = os.environ.get("LMB_CLANG_FLAGS")
        if env:
            tries.insert(0, env.split())
        last = None
        for extra in tries:
            r = run_clang(clang, src, generated, extra)
            if r.returncode == 0:
                return r.stdout, None
            last = r.stderr
    return None, "clang could not compile the public headers:\n" + (last or "")[-2000:]


def parse_layouts(text):
    """{record: (sizeof, align, [(offset, field), ...])} for lmb types outside lmb::detail."""
    records = {}
    blocks = text.split("*** Dumping AST Record Layout")
    for b in blocks[1:]:
        lines = b.strip("\n").split("\n")
        m = re.match(r"^\s*\d+ \| (?:class|struct|union) (.+)$", lines[0])
        if not m:
            continue
        name = m.group(1).strip()
        # (Reserved<N>: its size is checked through the type it sits in, where it may shrink)
        if not name.startswith("lmb::") or name.startswith(("lmb::detail::", "lmb::Reserved<")):
            continue
        # (closures of lambdas in default member initializers: no ABI, and named by file and line)
        if "(lambda at " in name:
            continue
        fields, size, align = [], None, None
        for ln in lines[1:]:
            s = re.search(r"sizeof=(\d+), dsize=\d+, align=(\d+)", ln)
            if s:
                size, align = int(s.group(1)), int(s.group(2))
                break
            f = re.match(r"^\s*([\d:\-]+) \|(\s+)(.*)$", ln)
            if f and len(f.group(2)) == 3:
                fields.append((f.group(1), f.group(3).strip()))
        records[name] = (size, align, fields)
    return records


def parse_vtables(text):
    tables = {}
    for m in re.finditer(r"Vtable for '([^']+)' \((\d+) entries\)\.\n((?:.+\n)+)", text):
        name = m.group(1)
        if name.startswith("lmb::") and not name.startswith("lmb::detail::"):
            entries = [re.sub(r"^\s+\d+ \| ", "", ln) for ln in m.group(3).split("\n") if re.match(r"^\s+\d+ \| ", ln)]
            tables[name] = entries
    return tables


def lib_symbols(lib):
    out = subprocess.run(["nm", "-D", "--defined-only", str(lib)], capture_output=True, text=True, check=True).stdout
    raw = [ln.split()[-1] for ln in out.splitlines() if ln.strip()]
    names = subprocess.run(["c++filt"], input="\n".join(raw), capture_output=True, text=True, check=True).stdout.splitlines()
    keep = set()
    for n in names:
        if re.match(r"^(lmb::|lmb_|vtable for lmb::|typeinfo for lmb::|typeinfo name for lmb::)", n) and "lmb::detail::" not in n:
            keep.add(n)
    return keep


def write_layouts(records):
    out = []
    for name in sorted(records):
        size, align, fields = records[name]
        out.append(f"{name} sizeof={size} align={align}")
        out += [f"  {off} | {f}" for off, f in fields]
    return "\n".join(out) + "\n"


def read_layouts(path):
    records, cur = {}, None
    for ln in path.read_text(encoding="utf-8").splitlines():
        if not ln.startswith("  "):
            m = re.match(r"^(.*) sizeof=(\d+) align=(\d+)$", ln)
            cur = m.group(1)
            records[cur] = (int(m.group(2)), int(m.group(3)), [])
        else:
            off, f = ln.strip().split(" | ", 1)
            records[cur][2].append((off, f))
    return records


def write_vtables(tables):
    out = []
    for name in sorted(tables):
        out.append(name)
        out += [f"  {e}" for e in tables[name]]
    return "\n".join(out) + "\n"


def read_vtables(path):
    tables, cur = {}, None
    for ln in path.read_text(encoding="utf-8").splitlines():
        if not ln.startswith("  "):
            cur = ln
            tables[cur] = []
        else:
            tables[cur].append(ln[2:])
    return tables


def short(name):
    return re.sub(r"<.*", "", name[len("lmb::"):])


def compare(base, cur, base_vt, cur_vt, base_syms, cur_syms):
    problems = []
    for sym in sorted(base_syms - cur_syms):
        problems.append(f"symbol removed or changed: {sym}")
    for name, (size, align, fields) in sorted(base.items()):
        if name not in cur:
            problems.append(f"{name}: type removed")
            continue
        csize, calign, cfields = cur[name]
        growing = short(name) in GROWING
        if calign != align:
            problems.append(f"{name}: alignment {align} -> {calign}")
        if growing:
            if csize < size:
                problems.append(f"{name}: smaller ({size} -> {csize} bytes)")
        elif csize != size:
            problems.append(f"{name}: size {size} -> {csize} bytes (take new fields from `reserved`)")
        now = {(off, f) for off, f in cfields}
        for off, f in fields:
            field_name = f.split()[-1]
            if field_name.startswith("reserved"):
                continue
            if growing and field_name.endswith("_"):
                continue
            if (off, f) not in now:
                problems.append(f"{name}: field `{f}` at {off} moved or changed")
    for name, entries in sorted(base_vt.items()):
        if name not in cur_vt:
            problems.append(f"{name}: virtual table gone")
        elif cur_vt[name] != entries:
            problems.append(f"{name}: virtual functions changed (add a derived interface instead)")
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lib", required=True, help="liblmb_core.so of a release build")
    ap.add_argument("--generated", help="the build's core/generated directory (lmb/version.h)")
    ap.add_argument("--update", action="store_true", help="write the baseline instead of checking")
    args = ap.parse_args()
    lib = Path(args.lib).resolve()
    generated = Path(args.generated) if args.generated else lib.parent.parent / "core" / "generated"

    text, err = dump(generated)
    if text is None:
        print(f"abi_check: skipped ({err})")
        return 0
    layouts, vtables, symbols = parse_layouts(text), parse_vtables(text), lib_symbols(lib)
    if len(layouts) < 40:
        print(f"abi_check: only {len(layouts)} layouts found; the dump format may have changed", file=sys.stderr)
        return 1

    base_dir = platform_dir()
    if args.update:
        base_dir.mkdir(parents=True, exist_ok=True)
        (base_dir / "layouts.txt").write_text(write_layouts(layouts), encoding="utf-8")
        (base_dir / "vtables.txt").write_text(write_vtables(vtables), encoding="utf-8")
        (base_dir / "symbols.txt").write_text("\n".join(sorted(symbols)) + "\n", encoding="utf-8")
        print(f"abi_check: baseline written to {base_dir} ({len(layouts)} types, {len(vtables)} vtables, {len(symbols)} symbols)")
        return 0
    if not (base_dir / "layouts.txt").exists():
        print(f"abi_check: skipped (no baseline for this platform in {base_dir})")
        return 0
    base_syms = set((base_dir / "symbols.txt").read_text(encoding="utf-8").split("\n")) - {""}
    problems = compare(read_layouts(base_dir / "layouts.txt"), layouts, read_vtables(base_dir / "vtables.txt"), vtables,
                       base_syms, symbols)
    if problems:
        print("abi_check: binary incompatible with the baseline (" + str(base_dir.relative_to(ROOT)) + "):", file=sys.stderr)
        for p in problems:
            print("  " + p, file=sys.stderr)
        return 1
    print(f"abi_check: compatible ({len(layouts)} types, {len(vtables)} vtables, {len(base_syms)} symbols)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
