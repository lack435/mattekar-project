"""Run the cooked and base-only packaged runtime-content stress/visual gate."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ue" / "Tools"))
from manifest_io import write_json_atomic  # noqa: E402
from runtime_content_packaged_compare import PackagedCompareError, compare


CHUNK1_NAMES = (
    "pakchunk1-Windows.pak",
    "pakchunk1-Windows.utoc",
    "pakchunk1-Windows.ucas",
)
MANIFEST_CONTRACT = "mattekar.runtime-content-packaged-stress.v1"
GATE_CONTRACT = "mattekar.runtime-content-packaged-stress-gate.v1"


class GateRunError(RuntimeError):
    """The packaged gate could not produce valid evidence."""


def _load(path: Path) -> dict:
    try:
        value = json.loads(path.read_text(encoding="ascii"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise GateRunError(f"cannot read {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise GateRunError(f"{path} must contain a JSON object")
    return value


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _require_contract(value: dict, contract: str, path: Path) -> None:
    if value.get("schema") != 1 or value.get("contract") != contract:
        raise GateRunError(f"contract mismatch in {path}")


def _run_arm(executable: Path, mode: str, archive: Path, manifest: Path,
             gate: Path, output: Path, timeout_seconds: float) -> Path:
    log = output / f"{mode}.log"
    metrics = output / f"{mode}_metrics.json"
    log.unlink(missing_ok=True)
    metrics.unlink(missing_ok=True)
    command = [
        str(executable),
        "-AcRuntimeContentStress",
        f"-AcRuntimeContentStressMode={mode}",
        f"-AcRuntimeContentStressArchive={archive}",
        f"-AcRuntimeContentStressManifest={manifest}",
        f"-AcRuntimeContentStressGate={gate}",
        f"-AcRuntimeContentStressOutput={output}",
        f"-abslog={log}",
        "-ResX=1280", "-ResY=720", "-Windowed", "-NoSplash", "-NoSound",
        "-unattended", "-stdout", "-FullStdOutLogOutput", "-notraceserver",
    ]
    try:
        completed = subprocess.run(command, cwd=executable.parent, check=False,
                                   timeout=timeout_seconds)
    except subprocess.TimeoutExpired as exc:
        raise GateRunError(
            f"{mode} packaged run exceeded {timeout_seconds:g}s; log={log}") from exc
    # The Windows packaged launcher can propagate a nonzero wrapper status after the
    # engine has written a successful result and requested a zero-status exit. A fresh,
    # harness-owned metrics file is the authoritative result; it was removed above so a
    # failed launch cannot reuse evidence from an earlier arm.
    if not metrics.is_file():
        raise GateRunError(
            f"{mode} packaged run failed with exit {completed.returncode}; log={log}")
    value = _load(metrics)
    if not value.get("passed"):
        raise GateRunError(
            f"{mode} packaged harness reported failure (exit {completed.returncode}); "
            f"metrics={metrics}")
    return metrics


def run(stage: Path, archive: Path, manifest: Path, gate: Path, output: Path,
        timeout_seconds: float = 180.0) -> dict:
    stage = stage.resolve()
    archive = archive.resolve()
    manifest = manifest.resolve()
    gate = gate.resolve()
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    executable = stage / "Mattekar" / "Binaries" / "Win64" / "Mattekar.exe"
    paks = stage / "Mattekar" / "Content" / "Paks"
    if not executable.is_file():
        raise GateRunError(f"packaged executable is missing: {executable}")
    chunk1 = [paks / name for name in CHUNK1_NAMES]
    if not all(path.is_file() for path in chunk1):
        raise GateRunError("complete chunk-1 pak/utoc/ucas trio is required for the cooked arm")
    manifest_value = _load(manifest)
    _require_contract(manifest_value, MANIFEST_CONTRACT, manifest)
    if manifest_value.get("archive_sha256") != _sha256(archive):
        raise GateRunError("archive hash does not match the deterministic manifest")
    gate_value = _load(gate)
    _require_contract(gate_value, GATE_CONTRACT, gate)

    cooked_metrics = _run_arm(
        executable, "cooked", archive, manifest, gate, output, timeout_seconds)
    held = output / "chunk1-held"
    held.mkdir(exist_ok=True)
    moved: list[tuple[Path, Path]] = []
    try:
        for source in chunk1:
            target = held / source.name
            if target.exists():
                raise GateRunError(f"chunk hold target already exists: {target}")
            shutil.move(source, target)
            moved.append((source, target))
        if any(path.exists() for path in chunk1):
            raise GateRunError("base-only arm still has a chunk-1 file")
        runtime_metrics = _run_arm(
            executable, "runtime", archive, manifest, gate, output, timeout_seconds)
    finally:
        for source, target in reversed(moved):
            if target.exists():
                shutil.move(target, source)
        if held.exists() and not any(held.iterdir()):
            held.rmdir()
    try:
        report = compare(cooked_metrics, runtime_metrics, gate)
    except PackagedCompareError as exc:
        raise GateRunError(str(exc)) from exc
    report_path = output / "comparison.json"
    write_json_atomic(report_path, report, indent=2, sort_keys=True,
                      allow_nan=False, trailing_newline=True,
                      newline="\n", encoding="ascii")
    if not report["passed"]:
        raise GateRunError(f"packaged visual comparison missed a gate: {report_path}")
    return {"comparison": str(report_path), "passed": True}


def _main() -> int:
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path,
                        default=repo / "ue" / "Saved" / "StagedBuilds" / "Windows")
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--gate", type=Path,
                        default=repo / "tests" / "runtime_content" / "packaged_stress_gate.json")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--arm-timeout-seconds", type=float, default=180.0)
    args = parser.parse_args()
    try:
        if not math.isfinite(args.arm_timeout_seconds) or args.arm_timeout_seconds <= 0:
            raise GateRunError("--arm-timeout-seconds must be finite and positive")
        result = run(args.stage, args.archive, args.manifest, args.gate, args.out,
                     args.arm_timeout_seconds)
    except GateRunError as exc:
        print(f"runtime-content-packaged-gate: FAIL: {exc}", file=sys.stderr)
        return 1
    print(f"runtime-content-packaged-gate: PASS comparison={result['comparison']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
