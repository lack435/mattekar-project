"""Compile and run the native client core's tests (ADR 0059) with MSVC, outside the engine.

Each *_test.cpp here is a self-contained program with a main() that asserts the behaviour of the
core it links. Build the sources under ../AcClientCore/Private/AcCore into one library per run,
with ../AcClientCore/Public on the include path. The core builds without Unreal for x86 (the
bitness of the local differential runner) and x64 (the product).

Run it from a shell where `cl` is on PATH (a Developer Command Prompt, or after vcvarsall.bat
<arch>); --arch only names the outputs so x86 and x64 builds do not share objects:

    py ue/Plugins/AcBridge/Source/AcClientCoreTests/run_core_tests.py --arch x86
    py ue/Plugins/AcBridge/Source/AcClientCoreTests/run_core_tests.py --arch x64 physics_messages_test

Stdlib only; exit status is nonzero when any test fails to compile or run.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import os
import subprocess
import sys
import tempfile
from pathlib import Path

TEST_DIR = Path(__file__).resolve().parent
CORE_DIR = TEST_DIR.parent / "AcClientCore"
CORE_SOURCES = CORE_DIR / "Private" / "AcCore"
CORE_INCLUDE = CORE_DIR / "Public"
DEFAULT_OUT = TEST_DIR / "build"
CL_FLAGS = ("/nologo", "/std:c++17", "/EHsc", "/W4", "/WX")


def discover(names: list[str] | None = None) -> list[Path]:
    found = sorted(TEST_DIR.glob("*_test.cpp"))
    if not names:
        return found
    by_stem = {path.stem: path for path in found}
    missing = [name for name in names if Path(name).stem not in by_stem]
    if missing:
        raise SystemExit(f"no such core test: {', '.join(missing)}")
    return [by_stem[Path(name).stem] for name in names]


def build_core(work: Path, jobs: int) -> Path | None:
    sources = sorted(CORE_SOURCES.glob("*.cpp"))
    library = work / "AcClientCore.lib"
    compile_core = ["cl", *CL_FLAGS, "/c", f"/MP{jobs}", "/I", str(CORE_INCLUDE), *map(str, sources)]
    archive_core = ["lib", "/nologo", f"/OUT:{library.name}", *(source.with_suffix(".obj").name for source in sources)]
    for command in (compile_core, archive_core):
        build = subprocess.run(command, cwd=work, capture_output=True, text=True)
        if build.returncode != 0:
            print(f"FAIL  AcClientCore ({command[0]} exit {build.returncode}):\n{build.stdout}{build.stderr}",
                  file=sys.stderr, flush=True)
            return None
    return library


def run_one(test: Path, arch: str, out_dir: Path, library: Path) -> tuple[Path, bool, str]:
    work = out_dir / arch / test.stem
    work.mkdir(parents=True, exist_ok=True)
    exe = work / f"{test.stem}_{arch}.exe"
    command = ["cl", *CL_FLAGS, "/I", str(CORE_INCLUDE), str(test), str(library), f"/Fe:{exe}", f"/Fo:{work}{os.sep}"]
    build = subprocess.run(command, cwd=TEST_DIR, capture_output=True, text=True)
    if build.returncode != 0:
        return test, False, f"compile failed ({build.returncode}):\n{build.stdout}{build.stderr}"
    result = subprocess.run([str(exe)], cwd=TEST_DIR, capture_output=True, text=True)
    if result.returncode != 0:
        return test, False, f"exit {result.returncode}:\n{result.stdout}{result.stderr}"
    return test, True, ""


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--arch", default="x64", help="label for the outputs (x86 / x64)")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="build directory")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    parser.add_argument("tests", nargs="*", help="test stems to run (default: all)")
    args = parser.parse_args(argv)
    tests = discover(args.tests)
    if not tests:
        print(f"no *_test.cpp found under {TEST_DIR}", file=sys.stderr)
        return 1
    jobs = max(1, args.jobs)
    out_dir = args.out.resolve()
    arch_dir = out_dir / args.arch
    arch_dir.mkdir(parents=True, exist_ok=True)
    failures = 0
    with tempfile.TemporaryDirectory(prefix="core-", dir=arch_dir) as work:
        library = build_core(Path(work), jobs)
        if library is None:
            return 1
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            for test, ok, detail in pool.map(lambda path: run_one(path, args.arch, out_dir, library), tests):
                print(f"{'PASS' if ok else 'FAIL'}  {test.stem}", flush=True)
                if not ok:
                    failures += 1
                    print(detail, flush=True)
    print(f"{len(tests) - failures}/{len(tests)} core tests passed ({args.arch})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
