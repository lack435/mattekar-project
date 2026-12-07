"""What a player bundle lacks to run the cookless export (ADR 0055).

The player's content export runs every `cookless_export_steps` step with the bundled
embeddable Python and the bundle's own files. A step works only if the bundle carries
its entry module or script, every producer input (the static files the producer reads,
not the artifacts earlier install steps generate; every file of a directory input), and every module that entry imports,
transitively. A module outside the standard library is a gap too: the bundled Python
has no site-packages.

`make_product_bundle.py` refuses a bundle with any gap; the harness test runs the same
check on a bundle copied from the tree, so a step that depends on the developer checkout
fails in CI rather than in a player's install (the 2026-11-19 beta, #4432).
"""
from __future__ import annotations

import ast
from pathlib import Path
import sys


# Besides the root, pipeline modules put tools/ on sys.path and import its files top-level
# (manifest_io ships as tools/manifest_io.py), and a script's own folder is sys.path[0].
SEARCH_DIRS = ("", "tools")


def _module_file(root: Path, dotted: str, extra: tuple[Path, ...] = ()) -> Path | None:
    for folder in (*(root / name for name in SEARCH_DIRS), *extra):
        base = folder.joinpath(*dotted.split("."))
        for candidate in (base.with_suffix(".py"), base / "__init__.py"):
            if candidate.is_file():
                return candidate
    return None


def _is_optional(node: ast.AST, parents: dict[ast.AST, ast.AST]) -> bool:
    """An import inside `try:` whose handler catches ImportError is optional."""
    current = node
    while current in parents:
        parent = parents[current]
        if isinstance(parent, ast.Try) and current in parent.body:
            for handler in parent.handlers:
                names = handler.type.elts if isinstance(handler.type, ast.Tuple) else [handler.type]
                if any(isinstance(name, ast.Name)
                       and name.id in ("ImportError", "ModuleNotFoundError", "Exception")
                       for name in names):
                    return True
        current = parent
    return False


def _imports(path: Path, package: str) -> set[str]:
    """Absolute dotted names a module imports (relative imports resolved; optional ones skipped).
    `from a import b` yields both `a` and `a.b`; the caller keeps `a.b` only if it is a module."""
    tree = ast.parse(path.read_text(encoding="utf-8", errors="replace"))
    parents = {child: node for node in ast.walk(tree) for child in ast.iter_child_nodes(node)}
    names: set[str] = set()
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            if not _is_optional(node, parents):
                names.update(alias.name for alias in node.names)
        elif isinstance(node, ast.ImportFrom) and not _is_optional(node, parents):
            if node.level:
                parts = package.split(".") if package else []
                parts = parts[:len(parts) - (node.level - 1)] if node.level > 1 else parts
                base = ".".join([*parts, *([node.module] if node.module else [])])
            else:
                base = node.module or ""
            if base:
                names.add(base)
            names.update(f"{base}.{alias.name}" if base else alias.name for alias in node.names)
    return names


def _stdlib(name: str) -> bool:
    top = name.split(".")[0]
    return top in sys.stdlib_module_names or top in sys.builtin_module_names


def import_gaps(repo: Path, bundle: Path, entry: Path) -> list[str]:
    """Repo modules `entry` reaches that the bundle lacks, and non-stdlib modules it needs."""
    script_dir = (entry.parent,)
    repo_dirs = (repo / "ue" / "Tools", repo / entry.parent.relative_to(bundle))
    gaps: set[str] = set()
    seen: set[Path] = set()
    pending = [entry]
    while pending:
        path = pending.pop()
        if path in seen:
            continue
        seen.add(path)
        relative = path.relative_to(bundle)
        package = ".".join(relative.parent.parts) if path.name == "__init__.py" \
            else ".".join(relative.with_suffix("").parts[:-1])
        for name in _imports(path, package):
            shipped = _module_file(bundle, name, script_dir)
            if shipped:
                pending.append(shipped)
                # Importing a.b.c runs a/__init__.py and a/b/__init__.py first.
                parts = name.split(".")
                for depth in range(1, len(parts)):
                    parent = _module_file(bundle, ".".join(parts[:depth]))
                    if parent:
                        pending.append(parent)
            elif _module_file(repo, name, repo_dirs):
                gaps.add(f"module {name} (in the checkout, not in the bundle)")
            elif "." in name and (_module_file(bundle, name.rsplit(".", 1)[0], script_dir)
                                  or _module_file(repo, name.rsplit(".", 1)[0], repo_dirs)):
                continue  # `from a import b` where b is a name inside module a
            elif not _stdlib(name) and not (repo / name.split(".")[0]).exists():
                gaps.add(f"module {name} (not in the bundled Python's standard library)")
    return sorted(gaps)


def _entries(step, repo: Path) -> list[str]:
    """Repo-relative entry modules (dotted) or scripts (posix paths) a step runs with Python."""
    command = list(step.command)
    entries = []
    for index, argument in enumerate(command):
        if argument == "-m" and index + 1 < len(command):
            entries.append(command[index + 1])
        elif argument.endswith(".py"):
            path = Path(argument)
            try:
                entries.append(path.resolve().relative_to(repo.resolve()).as_posix())
            except ValueError:
                entries.append(argument)
    return entries


def step_gaps(steps, repo: Path, bundle: Path) -> dict[str, list[str]]:
    """{step label: what the bundle lacks for it}; steps the bundle fully serves are absent."""
    repo, bundle = Path(repo).resolve(), Path(bundle).resolve()
    report: dict[str, list[str]] = {}
    for step in steps:
        gaps: list[str] = []
        for entry in _entries(step, repo):
            if entry.endswith(".py"):
                shipped = bundle / entry if not Path(entry).is_absolute() else None
                if not shipped or not shipped.is_file():
                    gaps.append(f"script {entry}")
                    continue
            else:
                shipped = _module_file(bundle, entry)
                if not shipped:
                    gaps.append(f"module {entry}")
                    continue
            gaps.extend(import_gaps(repo, bundle, shipped))
        for value in step.producer_inputs:
            source = Path(value).resolve()
            try:
                relative = source.relative_to(repo)
            except ValueError:
                gaps.append(f"producer input outside the checkout: {source}")
                continue
            if not source.exists():
                gaps.append(f"producer input {relative.as_posix()} (missing in the checkout too)")
                continue
            # Every file of a directory input ships: a producer may read any of it, and a partial
            # copy would hide one missing member among its siblings. Declare the narrowest
            # directory or the exact files a producer reads.
            files = [source] if source.is_file() else sorted(
                path for path in source.rglob("*") if path.is_file()
                and "__pycache__" not in path.parts and path.suffix.lower() != ".pyc")
            for path in files:
                if not (bundle / path.relative_to(repo)).is_file():
                    gaps.append(f"producer input {path.relative_to(repo).as_posix()}")
        if gaps:
            report[step.label] = sorted(set(gaps))
    return report


def export_step_gaps(repo: Path, bundle: Path) -> dict[str, list[str]]:
    """`step_gaps` over the real cookless export steps (their paths only; nothing runs)."""
    from tools.rendition import cookless_content_pack_v1 as cookless
    scratch = Path(bundle) / ".export-step-closure"
    steps = cookless.cookless_export_steps(scratch / "dat", scratch / "loose", scratch / "source")
    return step_gaps(steps, repo, bundle)


def describe(report: dict[str, list[str]], limit: int = 12) -> str:
    lines = []
    for label, gaps in sorted(report.items()):
        lines.append(f"  {label}: {len(gaps)} missing")
        lines.extend(f"    {gap}" for gap in gaps[:limit])
        if len(gaps) > limit:
            lines.append(f"    ... and {len(gaps) - limit} more")
    return "\n".join(lines)
