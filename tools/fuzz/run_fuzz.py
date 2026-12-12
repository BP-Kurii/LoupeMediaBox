#!/usr/bin/env python3
"""Runs the libFuzzer targets (tests/fuzz) one after another, CPU only.

    python3 tools/fuzz/run_fuzz.py [--time 300] [--jobs 4] [--build] [target ...]

--build configures and builds the preset linux-fuzz (clang) first. Each target starts from
its corpus in build/linux-fuzz/corpus/<target> (kept between runs) plus the seed folders
from tests/data. Findings (crashes, timeouts, out-of-memory) land in
build/linux-fuzz/findings/<target>/; once fixed, copy them to tests/fuzz/findings/<target>/,
where CTest (lmb_fuzz_replay) runs them in every build.

Runs on CPUs 2-31 (CPU 0/1 of this machine compute wrongly at times) under a memory limit.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BUILD = os.path.join(ROOT, "build", "linux-fuzz")
FUZZER = os.path.join(BUILD, "bin", "lmb_fuzz")
TARGETS = ["image", "deep", "frames", "psd", "svg", "font", "icc", "exif", "zip", "inflate"]
SEEDS = {  # the same folders as tests/fuzz/fuzz_targets.cpp
    "image": ["png", "png_bad", "bmp", "jpeg", "jpeg_bad", "jpeg_ext", "jpeg_ext_ijg", "gif", "webp", "tiff", "tiff_ext", "psd",
              "qoi", "pnm", "ico", "tga", "eps", "heif", "svg"],
    "deep": ["png", "jpeg_ext", "psd", "tiff", "tiff_ext"],
    "frames": ["gif", "apng", "webp"],
    "psd": ["psd", "psd_layers"],
    "svg": ["svg"],
    "font": [],
    "icc": ["icc"],
    "exif": ["tiff"],
    "zip": ["zip"],
    "inflate": ["zlib"],
}


def clang_flags():
    """clang picks the newest GCC folder, which may lack libstdc++: point it at one that has it."""
    for d in sorted(glob.glob("/usr/lib/gcc/x86_64-linux-gnu/*"), key=lambda p: [int(x) for x in os.path.basename(p).split(".") if x.isdigit()],
                    reverse=True):
        if glob.glob(f"/usr/include/c++/{os.path.basename(d)}/vector"):
            return f"--gcc-install-dir={d}"
    return ""


def build():
    env = dict(os.environ, LMB_CLANG_FLAGS=os.environ.get("LMB_CLANG_FLAGS", clang_flags()))
    subprocess.run(["cmake", "--preset", "linux-fuzz"], cwd=ROOT, env=env, check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["taskset", "-c", "2-31", "cmake", "--build", "--preset", "linux-fuzz"], cwd=ROOT, env=env, check=True)


def font_seeds(folder):
    """A few small system fonts (TrueType and CFF), not kept in the repository."""
    os.makedirs(folder, exist_ok=True)
    found = sorted(glob.glob("/usr/share/fonts/**/*.ttf", recursive=True) + glob.glob("/usr/share/fonts/**/*.otf", recursive=True),
                   key=os.path.getsize)
    for path in found[:12]:
        shutil.copy(path, folder)
    return folder


def run(target, seconds, jobs, memory_gb):
    corpus = os.path.join(BUILD, "corpus", target)
    findings = os.path.join(BUILD, "findings", target)
    os.makedirs(corpus, exist_ok=True)
    os.makedirs(findings, exist_ok=True)
    seeds = [os.path.join(ROOT, "tests", "data", s) for s in SEEDS[target]]
    if target == "font":
        seeds.append(font_seeds(os.path.join(BUILD, "font_seeds")))
    before = set(os.listdir(findings))
    cmd = ["systemd-run", "--user", "--scope", "-q", "-p", f"MemoryMax={memory_gb}G", "-p", "MemorySwapMax=0",
           "taskset", "-c", "2-31", FUZZER, f"-max_total_time={seconds}", f"-fork={jobs}", "-ignore_crashes=1", "-ignore_timeouts=1",
           "-ignore_ooms=1", "-rss_limit_mb=2048", "-malloc_limit_mb=2048", "-timeout=20", "-max_len=1048576",
           f"-artifact_prefix={findings}/", corpus, *[s for s in seeds if os.path.isdir(s)]]
    env = dict(os.environ, LMB_FUZZ_TARGET=target, ASAN_OPTIONS="detect_leaks=0:allocator_may_return_null=1",
               UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1")
    log = os.path.join(BUILD, f"fuzz_{target}.log")
    start = time.time()
    with open(log, "w") as out:
        subprocess.run(cmd, env=env, stdout=out, stderr=subprocess.STDOUT)
    new = sorted(set(os.listdir(findings)) - before)
    print(f"{target:8s} {time.time() - start:6.0f} s  corpus {len(os.listdir(corpus)):5d}  new findings {len(new)}"
          + (": " + ", ".join(new) if new else ""), flush=True)
    return new


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("targets", nargs="*", default=TARGETS)
    ap.add_argument("--time", type=int, default=300, help="seconds per target")
    ap.add_argument("--jobs", type=int, default=4, help="parallel fuzzing processes")
    ap.add_argument("--memory", type=int, default=12, help="memory limit for all of them in GB")
    ap.add_argument("--build", action="store_true")
    args = ap.parse_args()
    if args.build or not os.path.exists(FUZZER):
        build()
    total = 0
    for t in args.targets:
        total += len(run(t, args.time, args.jobs, args.memory))
    print(f"{total} new findings" + (f" in {os.path.join(BUILD, 'findings')}" if total else ""))
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
