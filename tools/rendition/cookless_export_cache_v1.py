"""The cookless export cache's file-level pieces (ADR 0033), split out of
cookless_content_pack_v1.py, which re-exports every name: content hashing, the cache file,
output stats, the step dependency graph, and setting a step's earlier outputs aside while it
reruns. Nothing here reads cookless_content_pack_v1's re-rootable paths (configure_cache), so
the fingerprints that do (_portable_command, _step_fingerprint) stay there."""

from __future__ import annotations

import ast
import hashlib
import json
import os
import tempfile
import time
from functools import lru_cache
from pathlib import Path

from tools.rendition.activation_v1 import remove_name, replace_name

EXPORT_CACHE_SCHEMA = 1



def _hash_paths(paths, *, root=None, skip_python=False):
    """Hash file contents plus stable names; directories recursively include every regular file
    (with skip_python, every one but Python source: _python_closure_fingerprint covers that)."""
    files = []
    for value in paths:
        path = Path(value)
        if path.is_dir():
            files.extend(candidate for candidate in path.rglob("*")
                         if candidate.is_file()
                         and "__pycache__" not in candidate.parts
                         and candidate.suffix.lower() != ".pyc"
                         and not (skip_python and candidate.suffix.lower() == ".py"))
        elif path.is_file():
            if not (skip_python and path.suffix.lower() == ".py"):
                files.append(path)
        else:
            raise FileNotFoundError(f"cache fingerprint input missing: {path}")
    files = sorted(set(files), key=lambda value: str(value).replace("\\", "/").encode("utf-8"))
    digest = hashlib.sha256()
    for path in files:
        if root is not None:
            try:
                name = path.resolve().relative_to(Path(root).resolve()).as_posix()
            except ValueError:
                name = path.name
        else:
            name = path.name
        name_bytes = name.encode("utf-8")
        digest.update(len(name_bytes).to_bytes(4, "little"))
        digest.update(name_bytes)
        digest.update(path.stat().st_size.to_bytes(8, "little"))
        with path.open("rb") as handle:
            while chunk := handle.read(1024 * 1024):
                digest.update(chunk)
    return digest.hexdigest()


def _module_files(module, search_roots):
    """The source files importing `module` (dotted) executes: each package's __init__.py on the
    way and the module itself, from the first search root that has it. Empty outside the roots
    (the standard library, site-packages): those are fingerprinted by the Python version."""
    parts = module.split(".")
    for search_root in search_roots:
        files = []
        for depth in range(1, len(parts) + 1):
            base = Path(search_root).joinpath(*parts[:depth])
            if (base / "__init__.py").is_file():
                files.append(base / "__init__.py")
            elif depth == len(parts) and base.with_suffix(".py").is_file():
                files.append(base.with_suffix(".py"))
            elif not base.is_dir():
                break
        if files:
            return files
    return []


def _python_import_closure(script, *, root):
    """Normalized syntax for the script and each transitive local import, including lazy imports."""
    script = Path(script).resolve()
    root = Path(root).resolve()
    # sys.path as the producers run: the script's folder, the root, and tools/ (which pipeline
    # modules put on it to import its files top-level).
    search_roots = (script.parent, root, root / "tools")
    sources = {}
    module_paths = {}
    pending = [script]
    while pending:
        path = pending.pop()
        if path in sources:
            continue
        imports, syntax = _python_source(path, path.read_bytes())
        sources[path] = syntax
        for node in imports:
            if isinstance(node, ast.Import):
                modules = [alias.name for alias in node.names]
            else:
                if node.level:
                    package = path.parent
                    for _ in range(node.level - 1):
                        package = package.parent
                    try:
                        prefix = ".".join(package.relative_to(root).parts)
                    except ValueError:
                        continue
                    base = ".".join(part for part in (prefix, node.module or "") if part)
                else:
                    base = node.module
                # `from package import name` may name a submodule or an attribute: follow both.
                modules = [base] + [f"{base}.{alias.name}" for alias in node.names if alias.name != "*"]
            for module in modules:
                if module not in module_paths:
                    module_paths[module] = tuple(file.resolve() for file in _module_files(module, search_roots))
                pending.extend(module_paths[module])
    return sources


def _strip_docstrings(tree):
    for node in ast.walk(tree):
        if isinstance(node, (ast.Module, ast.ClassDef, ast.FunctionDef, ast.AsyncFunctionDef)):
            body = node.body
            if (body and isinstance(body[0], ast.Expr) and isinstance(body[0].value, ast.Constant)
                    and isinstance(body[0].value.value, str)):
                node.body = body[1:] or [ast.Pass()]
    return tree


@lru_cache(maxsize=128)
def _python_source(path, source):
    # Export and Local candidate fingerprints can share modules. Read the exact bytes on every
    # lookup, and reuse only parsing and normalization for the same bytes in this process.
    tree = ast.parse(source, filename=str(path))
    imports = tuple(node for node in ast.walk(tree) if isinstance(node, (ast.Import, ast.ImportFrom)))
    return imports, ast.dump(_strip_docstrings(tree)).encode("utf-8")


def _python_closure_fingerprint(script, *, root):
    """Fingerprint the code a Python producer runs (#7427): only the modules it imports, each as
    its syntax tree without docstrings, so a comment, docstring or layout edit, or an edit to a
    module beside it that it never imports, does not make the export redo the step. The Python
    version is fingerprinted beside this (the tree's shape depends on it)."""
    digest = hashlib.sha256()
    root = Path(root).resolve()
    sources = _python_import_closure(script, root=root)
    for path, syntax in sorted(sources.items()):
        try:
            name = path.relative_to(root).as_posix()
        except ValueError:
            name = path.name
        for part in (name.encode("utf-8"), syntax):
            digest.update(len(part).to_bytes(8, "little"))
            digest.update(part)
    return digest.hexdigest()


def _load_export_cache(path):
    try:
        value = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    if not isinstance(value, dict) or value.get("schema") != EXPORT_CACHE_SCHEMA:
        return {}
    entries = value.get("entries")
    return entries if isinstance(entries, dict) else {}


def _write_export_cache(path, entries):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = (json.dumps({"schema": EXPORT_CACHE_SCHEMA, "entries": entries},
                          sort_keys=True, indent=1) + "\n").encode("utf-8")
    handle, temporary = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(handle, "wb") as stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    except BaseException:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass
        raise


def _output_stats(outputs):
    stats = []
    for path in outputs:
        if not path.is_file():
            return None
        stat = path.stat()
        if stat.st_size == 0:
            return None
        # Size + mtime catches ordinary replacement/corruption while keeping hit validation O(file-count)
        # for the 750 MB / 611 MB corpora. A miss moves outputs aside before execution, so a successful
        # command cannot accidentally bless an untouched stale file under a new input fingerprint.
        stats.append({"path": str(path), "bytes": stat.st_size, "mtime_ns": stat.st_mtime_ns})
    return stats


def _evict_cache_entry(cache_path, entries, label):
    if label in entries:
        del entries[label]
        _write_export_cache(cache_path, entries)


def _export_step_dependencies(steps):
    """Return label dependencies inferred from declared generated inputs.

    Cache fingerprints must not read a generated input until its producer has completed. Keeping this
    relationship derived from the existing input/output declarations avoids a second hand-maintained graph.
    """
    steps = list(steps)
    labels = set()
    output_owner = {}
    for step in steps:
        if step.label in labels:
            raise ValueError(f"duplicate export step label: {step.label}")
        labels.add(step.label)
        for output in step.outputs:
            key = Path(output).resolve()
            previous = output_owner.get(key)
            if previous is not None:
                raise ValueError(
                    f"export output {output} is declared by both {previous!r} and {step.label!r}")
            output_owner[key] = step.label

    dependencies = {step.label: set() for step in steps}
    for step in steps:
        unknown = set(step.after) - labels
        if unknown:
            raise ValueError(f"export step {step.label!r} follows unknown steps: {sorted(unknown)}")
        dependencies[step.label].update(step.after)
        for input_path in step.inputs:
            producer = output_owner.get(Path(input_path).resolve())
            if producer is not None and producer != step.label:
                dependencies[step.label].add(producer)

    # Validate the complete graph before fingerprinting, invalidating, or launching any producer.
    remaining = {label: set(required) for label, required in dependencies.items()}
    ready = [label for label, required in remaining.items() if not required]
    visited = set()
    while ready:
        label = ready.pop()
        visited.add(label)
        for candidate, required in remaining.items():
            if label in required:
                required.remove(label)
                if not required and candidate not in visited:
                    ready.append(candidate)
    if len(visited) != len(steps):
        cycle = sorted(label for label in remaining if label not in visited)
        raise ValueError(f"export dependency cycle: {cycle}")
    return dependencies


def _prior_path(output: Path) -> Path:
    """Where a declared output waits while its step re-runs: beside it, so on the same volume."""
    return output.with_name(output.name + ".export-prior")


def _same_bytes(first: Path, second: Path) -> bool:
    """Whether two files hold identical bytes: sizes first, then a chunked compare."""
    if first.stat().st_size != second.stat().st_size:
        return False
    chunk = 1024 * 1024
    with first.open("rb") as left, second.open("rb") as right:
        while True:
            block = left.read(chunk)
            if block != right.read(chunk):
                return False
            if not block:
                return True


def _set_aside_outputs(outputs) -> dict[Path, Path]:
    """Move each declared output to its prior name before the producer runs; return the priors.

    The declared name is then empty, so a successful-but-no-op producer cannot commit stale bytes
    under a new fingerprint, and every producer writes a new file, never rewriting the old one:
    a player install's Local set hard-links (and has sealed) the file at that name (ADR 0028 s9).
    A prior already present was left by an earlier run of this step that failed, was interrupted
    or could not settle it: it is the older file, and whatever the name holds is about to be
    regenerated, so the name is cleared and the prior kept. Only a byte-identical new output ever
    puts a prior back, so whichever run left it, it cannot bless stale bytes."""
    priors = {}
    for output in outputs:
        prior = _prior_path(output)
        # A sealed name is read-only under Wine; remove_name clears that first (#7802).
        if prior.is_file():
            remove_name(output, missing_ok=True)
        elif output.is_file():
            os.replace(output, prior)
        else:
            remove_name(output, missing_ok=True)
            continue
        priors[output] = prior
    return priors


def _settle_priors(label, priors) -> bool:
    """After a successful step, put each prior back whose bytes the producer reproduced, and
    remove the rest. Returns whether every prior was settled.

    Putting the old file back (replace by rename) keeps the cache's name on the file every
    installed version's Local set links, so an identical re-export (a datpipe-only change reruns
    every datpipe step) does not stop the sets sharing it. Either way the name holds exactly the
    bytes this run produced. A prior that cannot be settled is reported and left for the step's
    next run, which reuses it as its prior."""
    start = time.monotonic()
    kept = 0
    settled = True
    for output, prior in priors.items():
        try:
            identical = _same_bytes(prior, output)
        except OSError:
            identical = False
        try:
            if identical:
                replace_name(prior, output)
                kept += 1
            else:
                remove_name(prior, missing_ok=True)
        except OSError as exc:
            settled = False
            print(f"[cookless] {label}: cannot settle {prior}: {exc}")
    print(f"[cookless] {label}: kept {kept} of {len(priors)} earlier output(s) byte-identical "
          f"(compared in {time.monotonic() - start:.1f}s)", flush=True)
    return settled
