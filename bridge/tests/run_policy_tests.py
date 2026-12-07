"""Compile and run every bridge policy test (bridge/tests/*_test.cpp) with MSVC.

Each *_test.cpp here is a self-contained program: a main() that asserts a deterministic
policy (channel sequencing, slot layout, inventory rules, ...) against the header it
includes. CI used to carry one hand-written `cl ... && x.exe` step per test, so a new
test needed a workflow edit and a forgotten one never ran (three particle policy tests
sat unwired for months). This driver globs the directory instead: a test runs because
the file exists.

Run it from a shell where `cl` is on PATH (a Developer Command Prompt, or after
vcvarsall.bat <arch>); the arch flag only names the output so x86 and x64 builds in the
same tree do not clobber each other:

    py bridge/tests/run_policy_tests.py --arch x86
    py bridge/tests/run_policy_tests.py --arch x64 inventory_transfer_policy_test

Stdlib only; exit status is nonzero when any test fails to compile or run.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import os
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TEST_DIR = Path(__file__).resolve().parent
DEFAULT_OUT = TEST_DIR / "build"

# The union of the include roots the tests draw on. Header basenames are unique across
# these directories, so one include set serves every test.
INCLUDE_DIRS = (
    Path("shared", "include"),
    Path("bridge", "src"),
    Path("ue", "Plugins", "AcBridge", "Source", "AcBridge", "Public"),
)
CL_FLAGS = ("/nologo", "/std:c++17", "/EHsc", "/W4", "/WX")


def discover(test_dir: Path, names: list[str] | None = None) -> list[Path]:
    """Every *_test.cpp in test_dir, sorted (empty when there are none; main() fails on that); `names` (stems, with or without .cpp)
    narrows the set and an unknown name is an error rather than a silent no-op."""
    found = sorted(test_dir.glob("*_test.cpp"))
    if not names:
        return found
    by_stem = {path.stem: path for path in found}
    missing = [n for n in names if Path(n).stem not in by_stem]
    if missing:
        raise SystemExit(f"no such policy test: {', '.join(missing)}")
    return [by_stem[Path(n).stem] for n in names]


def compile_command(source: Path, arch: str, out_dir: Path, repo: Path = REPO) -> tuple[list[str], Path]:
    """The cl invocation for one test and the exe it produces. Outputs go under
    out_dir/<arch>/ so x86 and x64 builds in the same tree never share an .obj."""
    arch_dir = out_dir / arch
    exe = arch_dir / f"{source.stem}_{arch}.exe"
    obj_dir = str(arch_dir) + os.sep
    cmd = ["cl", *CL_FLAGS]
    for inc in INCLUDE_DIRS:
        cmd += ["/I", str(repo / inc)]
    cmd += [str(source), f"/Fe:{exe}", f"/Fo:{obj_dir}"]
    return cmd, exe


def run_one(source: Path, arch: str, out_dir: Path) -> tuple[Path, bool, str]:
    cmd, exe = compile_command(source, arch, out_dir)
    build = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)
    if build.returncode != 0:
        return source, False, f"compile failed ({build.returncode}):\n{build.stdout}{build.stderr}"
    test = subprocess.run([str(exe)], cwd=REPO, capture_output=True, text=True)
    if test.returncode != 0:
        return source, False, f"exit {test.returncode}:\n{test.stdout}{test.stderr}"
    return source, True, ""


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--arch", default="x64", help="label for the output exes (x86 / x64)")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help="build directory")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    ap.add_argument("tests", nargs="*", help="test stems to run (default: all)")
    args = ap.parse_args(argv)

    sources = discover(TEST_DIR, args.tests)
    if not sources:
        # A green job that compiled nothing is worse than a red one.
        print(f"no *_test.cpp found under {TEST_DIR}", file=sys.stderr)
        return 1
    (args.out / args.arch).mkdir(parents=True, exist_ok=True)
    failures = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = [pool.submit(run_one, src, args.arch, args.out) for src in sources]
        for fut in futures:
            source, ok, detail = fut.result()
            print(f"{'PASS' if ok else 'FAIL'}  {source.stem}", flush=True)
            if not ok:
                failures += 1
                print(detail, flush=True)
    print(f"{len(sources) - failures}/{len(sources)} policy tests passed ({args.arch})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
