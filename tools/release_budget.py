#!/usr/bin/env python3
"""Size budgets for a player release (#3510), so authored art cannot grow the release unnoticed.

Two hard limits:

  * A cooked package (all its .uasset/.uexp/.ubulk/... files) may take at most
    PACKAGE_BUDGET_BYTES, unless EXCEPTIONS lists it; a listed package may not grow past its
    cap. The list only shrinks: an entry whose package is now within budget, or gone, fails
    until it is removed. make_product_bundle.py checks the cook it bundles.
  * A release may store at most RELEASE_BUDGET_BYTES (player_release.py publish refuses
    before uploading anything). It caps what the bucket costs: one release plus the world map,
    the setup downloads and the days two releases overlap, a little past R2's free 10 GB-month.

Raising a budget or adding an exception is a deliberate, reviewed change to this file or
EXCEPTIONS; prefer making the asset smaller (far LODs, collision from a low LOD, welded
geometry: docs/mattekar-authored-art-workflow.md).

Run against the last local cook:  py tools/release_budget.py [--cooked <Saved/Cooked/Windows/Mattekar>]
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
MIB = 1024 * 1024
GIB = 1024 * MIB
PACKAGE_BUDGET_BYTES = 32 * MIB
# Raised from 8 GiB (2026-11-19): payload maps baked to DDS (#4394) and new world art put a
# release at 9.2 GiB stored. The bucket now runs a little past R2's free 10 GB-month.
RELEASE_BUDGET_BYTES = 12 * GIB
EXCEPTIONS = REPO / "tools" / "release_budget_exceptions.json"
COOKED = REPO / "ue" / "Saved" / "Cooked" / "Windows" / "Mattekar"
# The cook's own bookkeeping, not shipped packages.
SKIPPED_DIRS = ("Metadata",)
# One file holding every material's shaders: any new material grows it, so a per-package cap would
# fail the bundle on ordinary work. The release budget still counts it.
UNBUDGETED_PREFIXES = ("Content/ShaderArchive-",)


class BudgetError(Exception):
    pass


def cooked_package_sizes(cooked: Path) -> dict[str, int]:
    """{package: bytes} of a cooked project tree, keyed by its path under `cooked` without
    extensions (Content/Mattekar/.../SM_Name); a package's files share the name up to its first
    dot (.uasset, .uexp, .ubulk, .m.ubulk, .uptnl, .umap)."""
    sizes: dict[str, int] = {}
    for root, dirs, names in os.walk(cooked):
        if Path(root) == cooked:
            dirs[:] = [name for name in dirs if name not in SKIPPED_DIRS]
        relative = Path(root).relative_to(cooked).as_posix()
        for name in names:
            key = f"{relative}/{name.split('.', 1)[0]}" if relative != "." else name.split(".", 1)[0]
            sizes[key] = sizes.get(key, 0) + os.path.getsize(os.path.join(root, name))
    return sizes


def load_exceptions(path: Path | None = None) -> dict[str, int]:
    path = path or EXCEPTIONS
    try:
        packages = json.loads(path.read_text(encoding="ascii"))["packages"]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise BudgetError(f"cannot read the budget exceptions {path}: {exc}") from exc
    if not isinstance(packages, dict) or not all(
            isinstance(cap, int) and cap > PACKAGE_BUDGET_BYTES for cap in packages.values()):
        raise BudgetError(f"{path}: packages must map each package to a cap in bytes above the "
                          f"{PACKAGE_BUDGET_BYTES // MIB} MiB budget")
    return packages


def _over(size: int, limit: int) -> str:
    # Exact bytes: a package a few KiB over its limit rounds to the same MiB as the limit.
    return f"{size / MIB:.1f} MiB cooked ({size:,} bytes), {size - limit:,} bytes over"


def package_problems(sizes: dict[str, int], exceptions: dict[str, int]) -> list[str]:
    """Why these cooked packages break the budget; empty when they keep it."""
    problems = []
    for package, size in sorted(sizes.items(), key=lambda item: -item[1]):
        if package.startswith(UNBUDGETED_PREFIXES):
            continue
        cap = exceptions.get(package)
        if cap is None and size > PACKAGE_BUDGET_BYTES:
            problems.append(f"{package}: {_over(size, PACKAGE_BUDGET_BYTES)} the "
                            f"{PACKAGE_BUDGET_BYTES // MIB} MiB package budget")
        elif cap is not None and size > cap:
            problems.append(f"{package}: {_over(size, cap)}; grew past its exception cap "
                            f"of {cap:,} bytes")
    for package, cap in sorted(exceptions.items()):
        if package not in sizes:
            problems.append(f"{package}: listed as an exception but not cooked; remove its entry")
        elif sizes[package] <= PACKAGE_BUDGET_BYTES:
            problems.append(f"{package}: now {sizes[package] / MIB:.1f} MiB, within budget; remove "
                            "its exception entry")
    return problems


def check_cook(cooked: Path | None = None, exceptions: Path | None = None) -> dict:
    """Check a cooked tree (default: the last local cook) against the package budget; raise
    BudgetError listing every problem."""
    cooked = cooked or COOKED
    if not cooked.is_dir():
        raise BudgetError(f"no cooked content at {cooked} (BuildCookRun ... -cook)")
    sizes = cooked_package_sizes(cooked)
    listed = load_exceptions(exceptions or EXCEPTIONS)
    problems = package_problems(sizes, listed)
    if problems:
        raise BudgetError("cooked packages break the size budget (#3510):\n  " + "\n  ".join(problems)
                          + "\nMake them smaller, or (deliberately) list them in "
                          "tools/release_budget_exceptions.json")
    largest = sorted(sizes.items(), key=lambda item: -item[1])[:10]
    return {"packages": len(sizes), "bytes": sum(sizes.values()),
            "excepted": len(listed),
            "largest": [{"package": name, "bytes": size} for name, size in largest]}


def check_release_stored(stored_bytes: int) -> None:
    if stored_bytes > RELEASE_BUDGET_BYTES:
        raise BudgetError(f"the release stores {stored_bytes / GIB:.2f} GiB, over the "
                          f"{RELEASE_BUDGET_BYTES // GIB} GiB release budget (#3510); make the "
                          f"content smaller before publishing (tools/release_budget.py)")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cooked", type=Path)
    args = parser.parse_args(argv)
    try:
        report = check_cook(args.cooked)
    except BudgetError as exc:
        print(f"release budget: {exc}", file=sys.stderr)
        return 1
    print(f"release budget: {report['packages']:,} cooked packages, {report['bytes'] / GIB:.2f} GiB; "
          f"none over {PACKAGE_BUDGET_BYTES // MIB} MiB except the {report['excepted']} listed")
    for entry in report["largest"]:
        print(f"  {entry['bytes'] / MIB:7.1f} MiB  {entry['package']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
