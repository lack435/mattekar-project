"""Fresh staged-Development identity and control transport for ADR 0024 C3.

The package surface must be the exact committed candidate, not whichever old
StagedBuilds directory happens to exist.  The build helper removes the old stage,
passes the source commit into UBT, runs the ordinary Development BuildCookRun, and
then writes a manifest over every staged payload file.  The live runner validates
every byte before launch.

The runtime command transport is deliberately tiny and certification-only.  The
runner creates a private directory and publishes one ASCII command file at a time;
the UE cursor-cert producer polls it only after joining the token-gated journal.
"""
from __future__ import annotations

import argparse
from collections.abc import Callable
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run_uat  # noqa: E402


SCHEMA = "mattekar.cursor-cert.package-manifest.v1"
CONTROL_DIR_ENV = "AC_CURSOR_CERT_CONTROL_DIR"
MANIFEST_NAME = "cursor-cert-package-manifest-v1.json"
STAGE_RELATIVE = Path("ue") / "Saved" / "StagedBuilds" / "Windows"
CHILD_EXE_RELATIVE = Path("Mattekar") / "Binaries" / "Win64" / "Mattekar.exe"


class PackageCertError(RuntimeError):
    """A package build, identity, or control-channel precondition failed."""


def _is_reparse(path: Path) -> bool:
    """Reject symlinks, junctions, and other Windows reparse points."""
    try:
        attributes = getattr(os.lstat(path), "st_file_attributes", 0)
    except OSError:
        return False
    return bool(path.is_symlink() or getattr(path, "is_junction", lambda: False)()
                or attributes & 0x400)


def _assert_confined_stage(repo: Path, stage: Path) -> Path:
    """Return the lexical absolute stage only when no child path redirects elsewhere."""
    repo = Path(os.path.abspath(repo))
    stage = Path(os.path.abspath(stage))
    expected = repo / STAGE_RELATIVE
    if stage != expected:
        raise PackageCertError(f"unexpected staged package path {stage}")
    current = stage
    while current != repo:
        if current.exists() and _is_reparse(current):
            raise PackageCertError(f"staged package path contains a reparse point: {current}")
        parent = current.parent
        if parent == current:
            raise PackageCertError(f"staged package path escapes the repository: {stage}")
        current = parent
    resolved_repo = repo.resolve()
    resolved_stage = stage.resolve()
    try:
        confined = os.path.commonpath([str(resolved_repo), str(resolved_stage)]) == str(resolved_repo)
    except ValueError:
        confined = False
    if not confined or resolved_stage != stage:
        raise PackageCertError(f"staged package resolves outside its lexical path: {stage}")
    return stage


def _sha256(path: Path, progress: Callable[[], None] | None = None) -> str:
    digest = hashlib.sha256()
    last_progress = time.monotonic()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
            now = time.monotonic()
            if progress is not None and now - last_progress >= 0.5:
                progress()
                last_progress = now
    return digest.hexdigest()


def _contains_bytes(path: Path, expected: bytes) -> bool:
    """Stream-search a binary without making a large staged executable resident."""
    if not expected:
        raise ValueError("expected byte identity must not be empty")
    overlap = b""
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            candidate = overlap + chunk
            if expected in candidate:
                return True
            overlap_size = len(expected) - 1
            overlap = candidate[-overlap_size:] if overlap_size else b""
    return False


def _invalidate_identity_build_inputs(repo: Path, identity_source: Path) -> int:
    """Force UBT to regenerate the env-derived definition and its consuming TU."""
    intermediate = Path(os.path.abspath(
        repo / "ue" / "Intermediate" / "Build" / "Win64"))
    repo = Path(os.path.abspath(repo))
    try:
        confined = os.path.commonpath([str(repo), str(intermediate)]) == str(repo)
    except ValueError:
        confined = False
    if not confined:
        raise PackageCertError("identity intermediate path escapes the repository")
    current = intermediate
    while current != repo:
        if current.exists() and _is_reparse(current):
            raise PackageCertError(
                f"identity intermediate path contains a reparse point: {current}")
        current = current.parent
    removed = 0
    try:
        if intermediate.is_dir():
            for root, directories, filenames in os.walk(
                    intermediate, topdown=True, followlinks=False):
                root_path = Path(root)
                for name in directories:
                    if _is_reparse(root_path / name):
                        raise PackageCertError(
                            "identity intermediate tree contains a reparse point: "
                            f"{root_path / name}")
                for name in filenames:
                    if name not in ("Definitions.AcBridge.h", "Definitions.AcBridge.h.old"):
                        continue
                    path = root_path / name
                    if _is_reparse(path):
                        raise PackageCertError(
                            f"identity definition is a reparse point: {path}")
                    path.unlink()
                    removed += 1
        os.utime(identity_source, None)
    except PackageCertError:
        raise
    except (OSError, ValueError) as exc:
        raise PackageCertError(
            f"could not invalidate compiled identity inputs: {exc}") from exc
    return removed


def _git(repo: Path, *args: str) -> str:
    try:
        result = subprocess.run(
            ["git", *args], cwd=repo, text=True, encoding="utf-8",
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    except (OSError, UnicodeError) as exc:
        raise PackageCertError(f"git {' '.join(args)} could not run: {exc}") from exc
    if result.returncode != 0:
        raise PackageCertError(
            f"git {' '.join(args)} failed: {result.stderr.strip() or result.stdout.strip()}")
    return result.stdout.strip()


def source_identity(repo: Path) -> tuple[str, bool]:
    """Return (HEAD, dirty), including untracked files in the dirty decision."""
    commit = _git(repo, "rev-parse", "HEAD").lower()
    if len(commit) != 40 or any(c not in "0123456789abcdef" for c in commit):
        raise PackageCertError(f"git returned an invalid source commit {commit!r}")
    dirty = bool(_git(repo, "status", "--porcelain", "--untracked-files=all"))
    return commit, dirty


def _identity_paths(stage: Path) -> list[Path]:
    if not stage.is_dir():
        raise PackageCertError(f"staged package directory does not exist: {stage}")
    paths = []
    def walk_error(exc: OSError) -> None:
        raise PackageCertError(f"cannot enumerate staged package: {exc}") from exc

    try:
        for root, directories, filenames in os.walk(
                stage, topdown=True, onerror=walk_error, followlinks=False):
            root_path = Path(root)
            for name in [*directories, *filenames]:
                path = root_path / name
                if _is_reparse(path):
                    raise PackageCertError(
                        f"staged package contains a reparse point: {path}")
            for name in filenames:
                path = root_path / name
                if path == stage / MANIFEST_NAME:
                    continue
                if not path.is_file():
                    raise PackageCertError(
                        f"staged package contains a non-file payload: {path}")
                paths.append(path)
    except PackageCertError:
        raise
    except (OSError, ValueError) as exc:
        raise PackageCertError(f"cannot enumerate staged package: {exc}") from exc
    return sorted(paths, key=lambda p: p.relative_to(stage).as_posix())


def _record(stage: Path, path: Path) -> dict:
    return {
        "path": path.relative_to(stage).as_posix(),
        "size": path.stat().st_size,
        "sha256": _sha256(path),
    }


def write_manifest(stage: Path, source_commit: str,
                   configuration: str = "Development") -> dict:
    try:
        return _write_manifest(stage, source_commit, configuration)
    except PackageCertError:
        raise
    except (OSError, ValueError) as exc:
        raise PackageCertError(f"cannot write staged package manifest: {exc}") from exc


def _write_manifest(stage: Path, source_commit: str,
                    configuration: str = "Development") -> dict:
    """Hash the exact runnable stage and durably write its strict identity manifest."""
    source_commit = source_commit.lower()
    if len(source_commit) != 40 or any(c not in "0123456789abcdef" for c in source_commit):
        raise PackageCertError("source_commit must be a lowercase 40-character SHA-1")
    paths = _identity_paths(stage)
    required = {Path("Mattekar.exe"), CHILD_EXE_RELATIVE}
    present = {path.relative_to(stage) for path in paths}
    missing = sorted(str(path) for path in required - present)
    if missing:
        raise PackageCertError(f"staged package is missing required executable(s): {missing}")
    manifest = {
        "schema": SCHEMA,
        "source_commit": source_commit,
        "source_dirty": False,
        "configuration": configuration,
        "files": [_record(stage, path) for path in paths],
    }
    payload = json.dumps(manifest, indent=2, sort_keys=True) + "\n"
    if not payload.isascii():
        raise PackageCertError("package manifest is not ASCII")
    target = stage / MANIFEST_NAME
    temporary = stage / (MANIFEST_NAME + ".tmp")
    temporary.write_text(payload, encoding="ascii")
    os.replace(temporary, target)
    return manifest


def _strict_record(record: object) -> tuple[str, int, str]:
    if not isinstance(record, dict) or set(record) != {"path", "size", "sha256"}:
        raise PackageCertError("package manifest contains a malformed file record")
    path = record["path"]
    size = record["size"]
    digest = record["sha256"]
    if (type(path) is not str or not path or "\\" in path
            or any(ord(character) < 0x20 or ord(character) > 0x7e for character in path)
            or any(character in ':*?"<>|' for character in path)):
        raise PackageCertError("package manifest file path must be a nonempty POSIX string")
    candidate = Path(path)
    if (candidate.is_absolute() or candidate.drive
            or ".." in candidate.parts or "." in candidate.parts):
        raise PackageCertError(f"package manifest path escapes the stage: {path!r}")
    if type(size) is not int or size < 0:
        raise PackageCertError(f"package manifest size is invalid for {path!r}")
    if (type(digest) is not str or len(digest) != 64
            or any(c not in "0123456789abcdef" for c in digest)):
        raise PackageCertError(f"package manifest SHA-256 is invalid for {path!r}")
    return path, size, digest


def validate_manifest(stage: Path, expected_commit: str,
                      progress: Callable[[], None] | None = None) -> dict:
    """Fail closed unless the manifest and every identity-bearing staged byte match."""
    stage = Path(stage)
    repo = stage.parents[3] if len(stage.parents) >= 4 else Path()
    stage = _assert_confined_stage(repo, stage)
    path = stage / MANIFEST_NAME
    try:
        raw = path.read_bytes()
        manifest = json.loads(raw.decode("ascii"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise PackageCertError(f"cannot read staged package manifest {path}: {exc}") from exc
    if not isinstance(manifest, dict):
        raise PackageCertError("package manifest root must be an object")
    required = {"schema", "source_commit", "source_dirty", "configuration", "files"}
    if set(manifest) != required:
        raise PackageCertError(
            f"package manifest keys differ from schema: {sorted(manifest)}")
    if manifest["schema"] != SCHEMA:
        raise PackageCertError(f"unsupported package manifest schema {manifest['schema']!r}")
    if type(manifest["source_commit"]) is not str:
        raise PackageCertError("package source_commit must be a string")
    if manifest["source_commit"].lower() != expected_commit.lower():
        raise PackageCertError(
            f"stale staged package: manifest commit {manifest['source_commit']} != "
            f"candidate {expected_commit}")
    if manifest["source_dirty"] is not False:
        raise PackageCertError("a package built from dirty source is ineligible")
    if manifest["configuration"] != "Development":
        raise PackageCertError(
            f"package configuration is {manifest['configuration']!r}, expected Development")
    if not isinstance(manifest["files"], list) or not manifest["files"]:
        raise PackageCertError("package manifest has no file identities")
    records = [_strict_record(record) for record in manifest["files"]]
    names = [record[0] for record in records]
    if names != sorted(names) or len(names) != len(set(names)):
        raise PackageCertError("package manifest file paths are not unique and sorted")
    actual_names = [path.relative_to(stage).as_posix() for path in _identity_paths(stage)]
    if names != actual_names:
        raise PackageCertError("staged identity-bearing file set differs from its manifest")
    for relative, expected_size, expected_hash in records:
        actual = stage / Path(relative)
        try:
            matches = (actual.stat().st_size == expected_size
                       and _sha256(actual, progress=progress) == expected_hash)
        except (OSError, ValueError) as exc:
            raise PackageCertError(
                f"staged package file is unreadable: {relative}: {exc}") from exc
        if not matches:
            raise PackageCertError(f"staged package byte identity mismatch: {relative}")
    return {
        "schema": SCHEMA,
        "source_commit": manifest["source_commit"],
        "configuration": manifest["configuration"],
        "manifest_sha256": hashlib.sha256(raw).hexdigest(),
        "file_count": len(records),
        "stage": str(stage.resolve()),
        "executable": str((stage / CHILD_EXE_RELATIVE).resolve()),
    }


def _remove_when_released(path: Path, deadline: float) -> None:
    """Unlink a response already read, retrying while Windows briefly holds it (#2519)."""
    while True:
        try:
            path.unlink()
            return
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.02)


class PackageControlBridge:
    """One-at-a-time file transport consumed by the token-gated packaged UE process."""

    def __init__(self, control_dir: Path, log_path: Path,
                 process=None, timeout: float = 15.0):
        self.control_dir = Path(control_dir)
        self.log_path = Path(log_path)
        self.process = process
        self.timeout = timeout
        self._sequence = 0

    def exec_console(self, command: str):
        try:
            return self._exec_console(command)
        except PackageCertError:
            raise
        except (OSError, UnicodeError, ValueError) as exc:
            raise PackageCertError(
                f"packaged command transport failed: {exc}") from exc

    def _exec_console(self, command: str):
        if (type(command) is not str or not command or not command.isascii()
                or any(ord(character) < 0x20 or ord(character) == 0x7f
                       for character in command)):
            raise PackageCertError(
                "package console command must be nonempty printable ASCII")
        if len(command) > 4096 or "\r" in command or "\n" in command:
            raise PackageCertError("package console command is too long or multiline")
        self._sequence += 1
        stem = f"{self._sequence:08d}"
        request = self.control_dir / f"{stem}.request"
        temporary = self.control_dir / f"{stem}.request.tmp"
        response = self.control_dir / f"{stem}.response"
        if request.exists() or temporary.exists() or response.exists():
            raise PackageCertError(
                f"package command transport filename collision for sequence {stem}")
        nonce = secrets.token_hex(16)
        temporary.write_text(
            f"nonce={nonce}\n{command}", encoding="ascii", newline="\n")
        os.replace(temporary, request)
        deadline = time.monotonic() + self.timeout
        busy = None
        while time.monotonic() < deadline:
            text = None
            answered = response.exists()
            if answered:
                try:
                    text = response.read_text(encoding="ascii").strip()
                except PermissionError as exc:
                    # Windows can deny an open of a file that os.replace (MoveFileEx)
                    # just renamed into place, and antivirus can hold it briefly, so
                    # access denied means "not ready yet" until the deadline (#2519).
                    busy = exc
            if text is not None:
                _remove_when_released(response, deadline)
                if text != f"accepted=1 nonce={nonce}":
                    raise PackageCertError(
                        f"packaged console command was not accepted: {text!r}")
                return {"accepted": True}
            # A response on disk was written before the process exited (a `quit` that
            # was accepted), so only an exit with no answer at all fails early.
            if (not answered and self.process is not None
                    and self.process.poll() is not None):
                request.unlink(missing_ok=True)
                raise PackageCertError(
                    f"packaged process exited with code {self.process.returncode} "
                    f"before accepting {command!r}")
            time.sleep(0.02)
        request.unlink(missing_ok=True)
        if busy is not None:
            raise PackageCertError(
                f"packaged console command timed out: {command!r} "
                f"(response stayed unreadable: {busy})")
        raise PackageCertError(f"packaged console command timed out: {command!r}")

    def stop_pie(self) -> None:
        """Package equivalent of PIE teardown: gracefully exit the owned game process."""
        if self.process is None:
            raise PackageCertError("no packaged process is owned for viewport teardown")
        self.exec_console("quit")
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                return
            time.sleep(0.05)
        raise PackageCertError("packaged process did not exit after the teardown command")


def build_package(repo: Path) -> dict:
    """Run a fresh Development BuildCookRun and bind the resulting stage to HEAD."""
    repo = repo.resolve()
    commit, dirty = source_identity(repo)
    if dirty:
        raise PackageCertError("a fresh certification package requires a clean worktree")
    stage = _assert_confined_stage(repo, repo / STAGE_RELATIVE)
    if stage.exists():
        try:
            shutil.rmtree(stage)
        except OSError as exc:
            raise PackageCertError(
                f"could not remove the prior confined package stage: {exc}") from exc
    runuat = run_uat.runuat_path(repo)
    project = repo / "ue" / "Mattekar.uproject"
    identity_source = (repo / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge"
                       / "Private" / "AcCursorCertJournal.cpp")
    if not runuat.is_file() or not project.is_file() or not identity_source.is_file():
        raise PackageCertError("BuildCookRun prerequisites are missing")
    # Earlier environment-derived ModuleRules definitions survived in both UBT's
    # generated header and UBA's action cache. Remove only AcBridge's generated
    # definitions, touch the consuming TU, pass the commit as an explicit target
    # definition, and disable both caches for this certification build.
    _invalidate_identity_build_inputs(repo, identity_source)
    ubt_args = ("-NoUBTMakefiles -NoUBA "
                f"-ProjectDefine:AC_CURSOR_CERT_SOURCE_COMMIT={commit}")
    uat_args = [
        "BuildCookRun", f"-project={project}", "-platform=Win64",
        "-clientconfig=Development", "-build", "-cook", "-stage", "-pak",
        "-skipdeploy", "-unattended", "-utf8output", f"-ubtargs={ubt_args}",
    ]
    try:
        command, env = run_uat.invocation(repo, uat_args, runuat=runuat)
        result = subprocess.run(command, cwd=repo, env=env, check=False)
    except (OSError, ValueError) as exc:
        raise PackageCertError(f"Development BuildCookRun could not start: {exc}") from exc
    if result.returncode != 0:
        raise PackageCertError(f"Development BuildCookRun failed with code {result.returncode}")
    final_commit, final_dirty = source_identity(repo)
    if final_dirty or final_commit != commit:
        raise PackageCertError(
            "source changed during BuildCookRun; refusing to bind the mixed stage")
    try:
        executable = stage / CHILD_EXE_RELATIVE
        compiled_identity_matches = any(
            _contains_bytes(executable, expected)
            for expected in (commit.encode("ascii"), commit.encode("utf-16le")))
    except (OSError, ValueError) as exc:
        raise PackageCertError(
            f"could not inspect the staged game build identity: {exc}") from exc
    if not compiled_identity_matches:
        raise PackageCertError(
            "staged game binary does not contain the requested source commit; "
            "UBT may have reused stale build rules")
    write_manifest(stage, commit)
    identity = validate_manifest(stage, commit)
    bound_commit, bound_dirty = source_identity(repo)
    if bound_dirty or bound_commit != commit:
        raise PackageCertError(
            "source changed while binding the staged package manifest")
    return identity


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true",
                        help="run a fresh Development BuildCookRun and write its manifest")
    parser.add_argument("--validate", action="store_true",
                        help="validate the current stage against clean HEAD")
    parser.add_argument("--repo", type=Path,
                        default=Path(__file__).resolve().parents[2])
    args = parser.parse_args(argv)
    if args.build == args.validate:
        parser.error("select exactly one of --build or --validate")
    try:
        commit, dirty = source_identity(args.repo)
        if dirty:
            raise PackageCertError("package validation requires a clean worktree")
        result = build_package(args.repo) if args.build else validate_manifest(
            args.repo / STAGE_RELATIVE, commit)
        print(json.dumps(result, indent=2, sort_keys=True))
        return 0
    except PackageCertError as exc:
        print(json.dumps({"error": str(exc), "ok": False}, indent=2, sort_keys=True))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
