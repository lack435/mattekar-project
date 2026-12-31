"""The cookless export cache's file-level pieces (ADR 0033), split out of
cookless_content_pack_v1.py, which re-exports every name: content hashing, the cache file,
output stats, the step dependency graph, and setting a step's earlier outputs aside while it
reruns. Nothing here reads cookless_content_pack_v1's re-rootable paths (configure_cache), so
the fingerprints that do (_portable_command, _step_fingerprint) stay there."""

from __future__ import annotations

import ast
import hashlib
import json
import time
from functools import lru_cache
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import shared_archives_v1 as shared_archives
from tools.rendition import strict_json
from tools.rendition import tier_files_v1 as tier_files
from tools.rendition.activation_v1 import remove_name, replace_name
from tools.rendition.shared_archives_v1 import same_bytes as _same_bytes

EXPORT_CACHE_SCHEMA = 1
INPUT_HASH_CACHE_NAME = "input-hash-cache-v1.json"
_INPUT_HASH_CACHE_MAX_ENTRIES = 64
# Beside the bundle's published datpipe: the export cache's exporter identity
# (datpipe_source_fingerprint), so a .NET patch on the build machine re-runs nothing.
DATPIPE_SOURCE_FINGERPRINT_NAME = "datpipe.source-fingerprint.txt"
# A datpipe source whose exports of the retail DATs are byte-identical to an earlier one's: its
# datpipe_source_fingerprint -> the earlier one. An update from the earlier one then keeps every
# retail player's export, and any other DATs export again (#9355). Add a pair only after comparing
# both datpipes' full exports of the RETAIL_DAT_CONTENT files, against the datpipe players have
# installed. Any later datpipe edit has another fingerprint, so a pair expires by itself.
RETAIL_OUTPUT_UNCHANGED_FROM = {
    "aa5f9095785d8daa0fac0c13ddd44e279b2ed4e83ad373661d45fbd9fe997958":
        "11d24b149d856c05f11bc4aea5e717582252d7623c696f64fc64b9ce1b162d8b",  # 2026.12.22.1
}
# The content fingerprint of the unpatched retail DATs those exports were compared on. Iteration
# numbers would not do: a modified DAT can keep retail's.
RETAIL_DAT_CONTENT = "5e5a4775bdf035977d7cdd1fa355444ee4d674e757df115f2324e215e7099122"
DATPIPE_SOURCE_SUFFIXES = frozenset({".cs", ".csproj", ".json", ".props", ".targets", ".resx"})
DATPIPE_SOURCE_EXCLUDED_DIRECTORIES = frozenset({"bin", "obj", "out", "Development"})



class SealedInputHashCache:
    """Persistent cache of ``_hash_paths`` digests for sets of sealed input files (e.g.
    ``shared_corpora``).

    Every file in a cached set must be confirmed sealed (Everyone DENY write/append DACL on
    Windows) and match its recorded ``(name, bytes, mtime_ns, dev, ino)`` before a digest is
    reused. Setup repair (``verify=True``) bypasses this cache and re-hashes every input."""

    def __init__(self, path: Path):
        self.path = Path(path)
        self.entries: dict[str, dict] = {}
        self.dirty = False
        try:
            data = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(data, dict) and data.get("schema") == 1 and isinstance(data.get("entries"), dict):
                self.entries = data["entries"]
        except (OSError, ValueError):
            self.entries = {}

    @staticmethod
    def _stamp_rows(entries) -> list[dict]:
        return [
            {
                "name": name,
                "bytes": status.st_size,
                "mtime_ns": str(status.st_mtime_ns),
                "dev": status.st_dev,
                "ino": status.st_ino,
            }
            for name, _path, status in entries
        ]

    @staticmethod
    def _key(entries) -> str:
        names = "\0".join(name for name, _path, _status in entries)
        return hashlib.sha256(names.encode("utf-8")).hexdigest()[:32]

    def lookup(self, entries) -> str | None:
        if not entries:
            return None
        row = self.entries.get(self._key(entries))
        if not isinstance(row, dict) or row.get("files") != self._stamp_rows(entries):
            return None
        digest = row.get("digest")
        if not isinstance(digest, str) or len(digest) != 64:
            return None
        if not all(activation.is_sealed(path) for _name, path, _status in entries):
            return None
        return digest

    def record(self, entries, digest: str) -> None:
        if not entries or not all(activation.is_sealed(path) for _name, path, _status in entries):
            return
        key = self._key(entries)
        row = {"files": self._stamp_rows(entries), "digest": digest}
        if self.entries.get(key) == row:
            return
        if len(self.entries) >= _INPUT_HASH_CACHE_MAX_ENTRIES and key not in self.entries:
            self.entries.pop(next(iter(self.entries)))
        self.entries[key] = row
        self.dirty = True

    def save(self) -> None:
        if not self.dirty:
            return
        try:
            strict_json.manifest_io().write_json_atomic(
                str(self.path), {"schema": 1, "entries": self.entries},
                indent=1, sort_keys=True, trailing_newline=True, encoding="utf-8", newline="\n")
            self.dirty = False
        except OSError:
            pass


def _hash_paths(paths, *, root=None, skip_python=False, memo=None, sealed_cache=None, verify=False,
                shared=None):
    """Hash file contents plus stable names; directories recursively include every regular file
    (with skip_python, every one but Python source: _python_closure_fingerprint covers that).
    `shared` maps an archive that shares records with another folder's to its cache record: it counts as the
    full archive datpipe wrote (shared_archives_v1)."""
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
    resolved_root = Path(root).resolve() if root is not None else None
    entries = []
    for path in files:
        if resolved_root is not None:
            try:
                name = path.resolve().relative_to(resolved_root).as_posix()
            except ValueError:
                name = path.name
        else:
            name = path.name
        entries.append((name, path, path.stat()))

    memo_key = (
        tuple((name, str(path), status.st_size, status.st_mtime_ns) for name, path, status in entries)
        if memo is not None else None)
    if memo is not None and memo_key in memo:
        return memo[memo_key]
    if not verify and sealed_cache is not None and entries:
        cached = sealed_cache.lookup(entries)
        if cached is not None:
            if memo is not None:
                memo[memo_key] = cached
            return cached

    digest = hashlib.sha256()
    for name, path, status in entries:
        name_bytes = name.encode("utf-8")
        digest.update(len(name_bytes).to_bytes(4, "little"))
        digest.update(name_bytes)
        if shared and path in shared:
            digest.update(shared_archives.full_bytes(shared[path]).to_bytes(8, "little"))
            for chunk in shared_archives.full_chunks(path, shared[path]):
                digest.update(chunk)
            continue
        digest.update(status.st_size.to_bytes(8, "little"))
        with path.open("rb") as handle:
            while chunk := handle.read(1024 * 1024):
                digest.update(chunk)
    result = digest.hexdigest()
    if memo is not None:
        memo[memo_key] = result
    if sealed_cache is not None and entries:
        sealed_cache.record(entries, result)
    return result


def verify_cached_step_outputs(step, cached_entry, current_stats, *,
                               expected_loose=None, verify_outputs=False,
                               expected_outputs_sha256=None, output_name_fn=None) -> bool:
    """Confirm cached outputs still match their stats and, where known, their sealed identity or
    SHA-256 digest.

    - Size or mtime change -> always caught immediately via ``outputs == current_stats``.
    - Replaced file (new inode) or stripped seal on a known loose output -> hashes that file and
      rebuilds the step on mismatch, even if size and mtime were forged.
    - ``expected_outputs_sha256`` (from a release step-equivalence table) -> verifies every
      declared output matches the exact SHA-256 the new exporter produced at release time
      (in O(1) via ``expected_loose`` or ``output_digests``, or by hashing on disk when absent
      or under repair).
    - ``verify_outputs=True`` (Setup repair) -> hashes every cached output with a known digest
      and rebuilds any step whose file differs.
    - An archive that shares another folder's records is checked with its base (shared_archives_v1): the
      digests known for its name are of the full archive, or of another version's."""
    if cached_entry.get("outputs") != current_stats:
        return False
    expected_loose = expected_loose or {}
    recorded_digests = cached_entry.get("output_digests")
    recorded_digests = recorded_digests if isinstance(recorded_digests, dict) else {}
    if expected_outputs_sha256 is not None:
        if output_name_fn is None:
            return False
        declared_names = {output_name_fn(output) for output in step.outputs}
        if declared_names != set(expected_outputs_sha256):
            return False
    shared = shared_archives.shared_records({step.label: cached_entry})
    for output in step.outputs:
        table_digest = (
            expected_outputs_sha256[output_name_fn(output)]
            if expected_outputs_sha256 is not None else None)
        if output in shared:
            try:
                usable = (shared_archives.is_intact(output, shared[output], verify=verify_outputs)
                          and (table_digest is None
                               or shared_archives.full_sha256(output, shared[output]) == table_digest))
            except (OSError, ValueError):
                usable = False
            if not usable:
                print(f"[cookless] {step.label}: {output.name} or the records it shares cannot be used; rebuilding",
                      flush=True)
                return False
            continue
        expected_digest = table_digest
        need_hash = False
        expected = expected_loose.get(output)
        if expected is not None:
            expected_bytes, expected_sha256, trusted_dev, trusted_ino = expected
            try:
                status = output.stat()
            except OSError:
                return False
            if status.st_size != expected_bytes:
                return False
            if table_digest is not None and expected_sha256 != table_digest:
                print(f"[cookless] {step.label}: cached output {output.name} differs from release digest; rebuilding",
                      flush=True)
                return False
            expected_digest = expected_sha256
            if verify_outputs:
                need_hash = True
            else:
                inode_ok = trusted_dev is None or (status.st_dev, status.st_ino) == (trusted_dev, trusted_ino)
                if not inode_ok or not activation.is_sealed(output):
                    need_hash = True
        else:
            recorded_hex = recorded_digests.get(str(output))
            recorded_digest = None
            if isinstance(recorded_hex, str) and len(recorded_hex) == 64:
                try:
                    recorded_digest = bytes.fromhex(recorded_hex)
                except ValueError:
                    return False
            if table_digest is not None:
                if recorded_digest is not None and recorded_digest != table_digest:
                    print(f"[cookless] {step.label}: cached output {output.name} differs from release digest; rebuilding",
                          flush=True)
                    return False
                expected_digest = table_digest
                if verify_outputs or recorded_digest is None:
                    need_hash = True
            elif verify_outputs and recorded_digest is not None:
                expected_digest = recorded_digest
                need_hash = True
        if need_hash and expected_digest is not None:
            try:
                actual = tier_files.sha256(output)
            except OSError:
                return False
            if actual != expected_digest:
                print(f"[cookless] {step.label}: cached output {output.name} failed integrity check; rebuilding",
                      flush=True)
                return False
    return True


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


@lru_cache(maxsize=512)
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
    # The shared atomic writer retries the replace while a scanner or indexer holds the file (#9055).
    strict_json.manifest_io().write_json_atomic(
        str(path), {"schema": EXPORT_CACHE_SCHEMA, "entries": entries},
        indent=1, sort_keys=True, trailing_newline=True, encoding="utf-8", newline="\n")


def _output_stats(outputs):
    """Each output's size and mtime, or None (a cache miss) when one is missing, empty or cannot be
    examined by this account."""
    stats = []
    for path in outputs:
        try:
            if not path.is_file():
                return None
            stat = path.stat()
        except OSError:
            return None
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
            try:
                replace_name(output, prior)
            except OSError as error:
                # Keeping the old file only lets an identical re-export put it back; without a
                # prior the name is just cleared and regenerated (#9055).
                print(f"[cookless] {output} cannot be set aside ({error}); regenerating it", flush=True)
                remove_name(output, missing_ok=True)
                continue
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
            elif shared_archives.is_shared(prior):
                # Compared once the new output shares its records too (shared_archives_v1).
                replace_name(prior, output.with_name(output.name + shared_archives.PRIOR_SUFFIX))
            else:
                remove_name(prior, missing_ok=True)
        except OSError as exc:
            settled = False
            print(f"[cookless] {label}: cannot settle {prior}: {exc}")
    print(f"[cookless] {label}: kept {kept} of {len(priors)} earlier output(s) byte-identical "
          f"(compared in {time.monotonic() - start:.1f}s)", flush=True)
    return settled


def datpipe_source_fingerprint(datpipe_source: Path) -> str:
    """The exporter's identity for the export cache, from what datpipe is built from: every
    C# source, project and embedded data file under `datpipe_source` except the developer-only
    commands the player bundle leaves out (#7471), line endings normalized. The bundle writes
    it beside the published datpipe (DATPIPE_SOURCE_FINGERPRINT_NAME).

    The published executable's bytes are no identity: the self-contained single file carries the
    .NET runtime, and a runtime or SDK patch on the build machine changes every byte of it (and
    the deterministic ids in datpipe.dll) with no datpipe change, so an update re-ran the whole
    export to byte-identical outputs. To force a re-export after a toolchain change, change
    datpipe.csproj."""
    root = Path(datpipe_source)
    files = []
    for path in root.rglob("*"):
        parts = path.relative_to(root).parts
        if (path.is_file() and parts[0] not in DATPIPE_SOURCE_EXCLUDED_DIRECTORIES
                and path.suffix.lower() in DATPIPE_SOURCE_SUFFIXES):
            files.append(("/".join(parts), path))
    if not any(name.lower().endswith(".csproj") for name, _path in files):
        raise FileNotFoundError(f"no datpipe project under {root}")
    digest = hashlib.sha256(b"MattekarDatPipeSourceV1\0")
    for name, path in sorted(files):
        content = path.read_bytes().replace(b"\r\n", b"\n")
        for part in (name.encode("utf-8"), hashlib.sha256(content).digest()):
            digest.update(len(part).to_bytes(4, "little") + part)
    return digest.hexdigest()


def _source_key(source_fingerprint: str) -> str:
    return hashlib.sha256(f"datpipe-source:{source_fingerprint}".encode("ascii")).hexdigest()


def export_datpipe_fingerprint(datpipe_fingerprint: str, dat_content: str) -> str:
    """The datpipe identity an export of these DATs is keyed by: `datpipe_fingerprint`, or for the
    retail DATs the earlier one's whose export it reproduces (RETAIL_OUTPUT_UNCHANGED_FROM)."""
    if dat_content != RETAIL_DAT_CONTENT:
        return datpipe_fingerprint
    return next((_source_key(earlier) for source, earlier in RETAIL_OUTPUT_UNCHANGED_FROM.items()
                 if _source_key(source) == datpipe_fingerprint), datpipe_fingerprint)


def published_source_fingerprint(published: Path, siblings) -> str | None:
    """The source fingerprint the bundle recorded beside the single-file datpipe `published`
    (whose loose `siblings` are the other .dll/.json files beside it), or None."""
    if siblings:
        # Loose payloads beside the apphost (a developer's publish) are hashed instead.
        return None
    try:
        value = (Path(published).parent / DATPIPE_SOURCE_FINGERPRINT_NAME).read_text(encoding="ascii").strip()
    except (OSError, UnicodeDecodeError):
        return None
    if len(value) != 64 or any(character not in "0123456789abcdef" for character in value):
        return None
    return _source_key(value)
