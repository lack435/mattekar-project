#!/usr/bin/env python3
"""ADR 0025 audio conformance fixture validation and measurement.

The Unreal capture commandlet writes raw interleaved float32 PCM. This tool owns
the portable side of the contract: it validates the frozen section-7 matrix,
seals captures with hashes, checks both engines' repeatability runs, and emits
cross-engine measurements. P3's harness panner remains provisional; P5's built-in
panner model may falsify a threshold gate but cannot certify a passing shipped path.

No missing fixture is a skip. The P3 gate requires two complete DirectSound runs
and two complete Unreal runs; absent or malformed input exits nonzero.
"""

from __future__ import annotations

import argparse
import array
import hashlib
import json
import math
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

_REPO = Path(__file__).resolve().parents[2]
_UE_TOOLS = str(_REPO / "ue" / "Tools")
sys.path.insert(0, _UE_TOOLS)
try:
    import manifest_io  # noqa: E402
finally:
    sys.path.remove(_UE_TOOLS)

try:
    import numpy as _np
except ImportError:  # Small fixtures/tests still work; setup.bat installs numpy for full runs.
    _np = None


CONTRACT_SCHEMA = "mattekar.audio-conformance.v1"
RUN_SCHEMA = "mattekar.audio-conformance-run.v3"
REPORT_SCHEMA = "mattekar.audio-conformance-report.v1"
UE_CAPTURE_SCHEMA_V1 = "mattekar.audio-conformance-capture.v1"
UE_CAPTURE_SCHEMA_V2 = "mattekar.audio-conformance-capture.v2"
DIRECTSOUND_PRESENTATION_PATH = "retail-directsound-v1"
PROVISIONAL_PRESENTATION_PATH = "harness-directsound-channel-law-v1"
P5_PANNER_MODEL_PATH = "shipped-faithful-built-in-panner-model-v2"
# ADR 0025 section 7: the certification corpus is a fixed selection of exactly this many
# Wave DIDs. The offline tests patch it down so a synthetic matrix stays small.
CORPUS_DID_COUNT = 24
PANS = (-1500, 0, 1500)
GAINS = (0, -1000, -4900)
SCENARIO_VOICES = {"alone": 1, "simultaneous8": 8, "burst20": 20}
SILENCE_DBFS = -70.0
SILENCE_LINEAR = 10.0 ** (SILENCE_DBFS / 20.0)
RELATIVE_ERROR_DB = -40.0
THIRD_OCTAVE_DB = 1.0
MIN_CORRELATION = 0.99
MAX_ONSET_MS = 2.0
MAX_LAG_MS = 2.0
MAX_DRIFT_MS = 1.0
CLIP_COUNT_FRACTION = 0.001
ANALYSIS_WINDOW_MS = 100.0
ONSET_HOLD_MS = 1.0
CONTENT_FLOOR = 10.0 ** (-70.0 / 20.0)
CASE_ID_RE = re.compile(r"^[A-Za-z0-9_.-]+$")
DID_RE = re.compile(r"^0x0A[0-9A-F]{6}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")


class ContractError(ValueError):
    pass


def _decode_json_bytes(path: Path, raw: bytes) -> dict:
    def reject_constant(value: str):
        raise ValueError(f"non-finite JSON number: {value}")

    try:
        value = json.loads(raw.decode("ascii"), parse_constant=reject_constant)
    except (UnicodeError, ValueError) as exc:
        raise ContractError(f"cannot read JSON {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise ContractError(f"JSON root must be an object: {path}")
    return value


def _read_json_bytes(path: Path) -> tuple[dict, bytes]:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise ContractError(f"cannot read JSON {path}: {exc}") from exc
    value = _decode_json_bytes(path, raw)
    return value, raw


def _read_json(path: Path) -> dict:
    return _read_json_bytes(path)[0]


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _require_int(value, field: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ContractError(f"{field} must be an integer")
    return value


def _require_number(value, field: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ContractError(f"{field} must be numeric")
    result = float(value)
    if not math.isfinite(result):
        raise ContractError(f"{field} must be finite")
    return result


def _require_did(value, field: str) -> str:
    if not isinstance(value, str) or not DID_RE.fullmatch(value):
        raise ContractError(f"{field} must be an uppercase 0x0A Wave DID")
    return value


def _safe_artifact(value, field: str) -> str:
    if not isinstance(value, str) or not value.endswith(".f32le"):
        raise ContractError(f"{field} must name a .f32le artifact")
    path = Path(value)
    if path.is_absolute() or ".." in path.parts or not path.parts:
        raise ContractError(f"{field} must be a safe relative path")
    if any(part in ("", ".") or ":" in part for part in path.parts):
        raise ContractError(f"{field} contains an unsafe path component")
    return path.as_posix()


def contract_sha256(path: Path) -> str:
    return _sha256(path)


def validate_contract(path: Path, *, raw: bytes | None = None) -> dict:
    root = _read_json(path) if raw is None else _decode_json_bytes(path, raw)
    if root.get("schema") != CONTRACT_SCHEMA:
        raise ContractError(f"schema must be {CONTRACT_SCHEMA}")

    conditions = root.get("conditions")
    if not isinstance(conditions, dict):
        raise ContractError("conditions must be an object")
    sample_rate = _require_int(conditions.get("sample_rate"), "conditions.sample_rate")
    channels = _require_int(conditions.get("channels"), "conditions.channels")
    quantum = _require_int(conditions.get("render_quantum_frames"),
                           "conditions.render_quantum_frames")
    if sample_rate <= 0 or channels != 2 or quantum <= 0:
        raise ContractError("conditions require a positive sample rate, stereo, and a positive quantum")
    for field in ("endpoint", "endpoint_id", "endpoint_native_format",
                  "directsound_resampler", "unreal_resampler",
                  "sample_format", "channel_layout", "system_effects_probe"):
        if not isinstance(conditions.get(field), str) or not conditions[field].strip():
            raise ContractError(f"conditions.{field} must be a non-empty string")
    if conditions.get("system_effects") is not False:
        raise ContractError("conditions.system_effects must be false")
    if conditions.get("spatial_processing") is not False:
        raise ContractError("conditions.spatial_processing must be false")
    if conditions.get("normalization") is not False:
        raise ContractError("conditions.normalization must be false")
    endpoint_master_volume = _require_number(
        conditions.get("endpoint_master_volume"), "conditions.endpoint_master_volume")
    if endpoint_master_volume != 1.0:
        raise ContractError("conditions.endpoint_master_volume must be 1.0")
    if conditions.get("sample_format") != "float32le":
        raise ContractError("conditions.sample_format must be float32le")
    if conditions.get("channel_layout") != "stereo-fl-fr":
        raise ContractError("conditions.channel_layout must be stereo-fl-fr")

    corpus = root.get("corpus")
    if not isinstance(corpus, list) or len(corpus) != CORPUS_DID_COUNT:
        raise ContractError(f"corpus must contain exactly {CORPUS_DID_COUNT} DIDs")
    normalized_corpus = [_require_did(value, f"corpus[{index}]")
                         for index, value in enumerate(corpus)]
    if len(set(normalized_corpus)) != CORPUS_DID_COUNT:
        raise ContractError("corpus DIDs must be unique")
    corpus_wav_sha256 = root.get("corpus_wav_sha256")
    if (not isinstance(corpus_wav_sha256, dict)
            or set(corpus_wav_sha256) != set(normalized_corpus)):
        raise ContractError("corpus_wav_sha256 must contain exactly the corpus DIDs")
    for did, digest in corpus_wav_sha256.items():
        if not isinstance(digest, str) or not SHA256_RE.fullmatch(digest):
            raise ContractError(f"corpus_wav_sha256[{did}] must be lowercase SHA-256")

    cases = root.get("cases")
    expected_count = len(corpus) * len(PANS) * len(GAINS) * len(SCENARIO_VOICES)
    if not isinstance(cases, list) or len(cases) != expected_count:
        raise ContractError(f"cases must contain the complete {expected_count}-cell matrix")

    seen_cells: set[tuple[str, int, int, str]] = set()
    seen_ids: set[str] = set()
    seen_artifacts: set[str] = set()
    for case_index, case in enumerate(cases):
        prefix = f"cases[{case_index}]"
        if not isinstance(case, dict):
            raise ContractError(f"{prefix} must be an object")
        case_id = case.get("id")
        if not isinstance(case_id, str) or not CASE_ID_RE.fullmatch(case_id):
            raise ContractError(f"{prefix}.id must match {CASE_ID_RE.pattern}")
        if case_id in seen_ids:
            raise ContractError(f"duplicate case id: {case_id}")
        seen_ids.add(case_id)
        artifact = _safe_artifact(case.get("artifact"), f"{prefix}.artifact")
        if artifact in seen_artifacts:
            raise ContractError(f"duplicate artifact path: {artifact}")
        seen_artifacts.add(artifact)

        did = _require_did(case.get("primary_did"), f"{prefix}.primary_did")
        pan = _require_int(case.get("pan"), f"{prefix}.pan")
        gain = _require_int(case.get("gain"), f"{prefix}.gain")
        scenario = case.get("scenario")
        if did not in normalized_corpus or pan not in PANS or gain not in GAINS:
            raise ContractError(f"{prefix} identifies a cell outside the frozen matrix")
        if scenario not in SCENARIO_VOICES:
            raise ContractError(f"{prefix}.scenario is not a frozen matrix scenario")
        cell = (did, pan, gain, scenario)
        if cell in seen_cells:
            raise ContractError(f"duplicate matrix cell: {cell}")
        seen_cells.add(cell)

        capture_frames = _require_int(case.get("capture_frames"), f"{prefix}.capture_frames")
        if capture_frames <= 0 or capture_frames % quantum:
            raise ContractError(f"{prefix}.capture_frames must be a positive quantum multiple")
        voices = case.get("voices")
        expected_voices = SCENARIO_VOICES[scenario]
        if not isinstance(voices, list) or len(voices) != expected_voices:
            raise ContractError(f"{prefix}.voices must contain exactly {expected_voices} entries")
        for voice_index, voice in enumerate(voices):
            voice_prefix = f"{prefix}.voices[{voice_index}]"
            if not isinstance(voice, dict):
                raise ContractError(f"{voice_prefix} must be an object")
            voice_did = _require_did(voice.get("did"), f"{voice_prefix}.did")
            voice_pan = _require_int(voice.get("pan"), f"{voice_prefix}.pan")
            voice_gain = _require_int(voice.get("gain"), f"{voice_prefix}.gain")
            priority = _require_number(voice.get("ring_priority"),
                                       f"{voice_prefix}.ring_priority")
            start_frame = _require_int(voice.get("start_frame"), f"{voice_prefix}.start_frame")
            if voice_did not in normalized_corpus:
                raise ContractError(f"{voice_prefix}.did is outside the frozen corpus")
            if not -1500 <= voice_pan <= 1500:
                raise ContractError(f"{voice_prefix}.pan is outside the measured client range")
            if not -5000 <= voice_gain <= 0:
                raise ContractError(f"{voice_prefix}.gain is outside the client dispatch range")
            if priority < 0.0 or start_frame < 0 or start_frame >= capture_frames:
                raise ContractError(f"{voice_prefix} has invalid priority/start_frame")
            if start_frame % quantum:
                raise ContractError(f"{voice_prefix}.start_frame must be a quantum multiple")
            if (voice_did, voice_pan, voice_gain) != (did, pan, gain):
                raise ContractError(
                    f"{voice_prefix} must match the cell's identical DID/pan/gain")
            if start_frame != quantum:
                raise ContractError(f"{voice_prefix}.start_frame must equal one quantum")
            if priority != float(voice_index % 4):
                raise ContractError(
                    f"{voice_prefix}.ring_priority must match the frozen admission order")

    expected_cells = {(did, pan, gain, scenario) for did in normalized_corpus
                      for pan in PANS for gain in GAINS for scenario in SCENARIO_VOICES}
    missing = expected_cells - seen_cells
    if missing:
        raise ContractError(f"matrix is incomplete; first missing cell: {sorted(missing)[0]}")
    return root


def _load_contract_snapshot(path: Path) -> tuple[dict, str]:
    _, raw = _read_json_bytes(path)
    return validate_contract(path, raw=raw), hashlib.sha256(raw).hexdigest()


def _load_f32(path: Path, channels: int):
    size = path.stat().st_size
    frame_bytes = channels * 4
    if size == 0 or size % frame_bytes:
        raise ContractError(f"PCM size is not a nonzero frame multiple: {path}")
    if _np is not None:
        values = _np.fromfile(path, dtype="<f4")
        if not _np.isfinite(values).all():
            raise ContractError(f"PCM contains non-finite samples: {path}")
        return values.reshape((-1, channels)).astype(_np.float64)
    values = array.array("f")
    with path.open("rb") as handle:
        values.fromfile(handle, size // 4)
    if sys.byteorder != "little":
        values.byteswap()
    rows = [tuple(float(values[i + channel]) for channel in range(channels))
            for i in range(0, len(values), channels)]
    if any(not math.isfinite(value) for row in rows for value in row):
        raise ContractError(f"PCM contains non-finite samples: {path}")
    return rows


def _capture_levels(samples, channels: int) -> tuple[float, float, list[float]]:
    if _np is not None and isinstance(samples, _np.ndarray):
        channel_peaks = [float(value) for value in _np.max(_np.abs(samples), axis=0)]
        rms = float(_np.sqrt(_np.mean(samples * samples)))
    else:
        channel_peaks = [max(abs(frame[channel]) for frame in samples)
                         for channel in range(channels)]
        rms = _rms([sample for frame in samples for sample in frame])
    return max(channel_peaks), rms, channel_peaks


def _expected_ring_outcome(scenario: str) -> tuple[int, int]:
    return (1, 3) if scenario == "burst20" else (0, 0)


def _validate_capture_metadata(
        contract: dict, capture_root: Path, engine: str,
        contract_digest: str | None = None) -> tuple[Path, str, str]:
    path = capture_root / "capture.json"
    document, raw = _read_json_bytes(path)
    conditions = contract["conditions"]
    if engine == "directsound":
        if document.get("Schema") != "mattekar.audio-conformance-directsound-capture.v1":
            raise ContractError("invalid DirectSound capture metadata schema")
        endpoint_name = document.get("Endpoint")
        expected_endpoint_name = conditions["endpoint"].split(" {", 1)[0]
        if (not isinstance(endpoint_name, str)
                or endpoint_name != expected_endpoint_name
                or document.get("endpoint_id") != conditions["endpoint_id"]
                or document.get("native_format") != conditions["endpoint_native_format"]
                or document.get("system_effects_probe") != conditions["system_effects_probe"]):
            raise ContractError("DirectSound capture conditions differ from the contract")
        fields = ("Id", "Artifact", "Frames", "Denied", "Evicted")
        presentation_path = DIRECTSOUND_PRESENTATION_PATH
    else:
        capture_schema = document.get("schema")
        if capture_schema not in (UE_CAPTURE_SCHEMA_V1, UE_CAPTURE_SCHEMA_V2):
            raise ContractError("invalid Unreal capture metadata schema")
        if capture_schema == UE_CAPTURE_SCHEMA_V1:
            presentation_path = PROVISIONAL_PRESENTATION_PATH
        else:
            presentation_path = document.get("presentation_path")
            if presentation_path != P5_PANNER_MODEL_PATH:
                raise ContractError("invalid P5 Unreal presentation path")
            if contract_digest is None or document.get("contract_sha256") != contract_digest:
                raise ContractError("P5 capture metadata is not bound to the contract")
        sample_rate = _require_int(document.get("sample_rate"), "capture sample_rate")
        channels = _require_int(document.get("channels"), "capture channels")
        quantum = _require_int(
            document.get("render_quantum_frames"), "capture render_quantum_frames")
        if (sample_rate != conditions["sample_rate"]
                or channels != conditions["channels"]
                or quantum != conditions["render_quantum_frames"]):
            raise ContractError("Unreal capture conditions differ from the contract")
        fields = ("id", "artifact", "frames", "denied", "evicted")

    if document.get("source_wav_sha256") != contract["corpus_wav_sha256"]:
        raise ContractError("capture source WAV hashes differ from the contract")

    raw_cases = document.get("Cases" if engine == "directsound" else "cases")
    if not isinstance(raw_cases, list):
        raise ContractError("capture metadata cases must be an array")
    id_field, artifact_field, frames_field, denied_field, evicted_field = fields
    indexed = {}
    for index, entry in enumerate(raw_cases):
        if not isinstance(entry, dict) or not isinstance(entry.get(id_field), str):
            raise ContractError(f"invalid capture metadata case at index {index}")
        if entry[id_field] in indexed:
            raise ContractError(f"duplicate capture metadata case: {entry[id_field]}")
        indexed[entry[id_field]] = entry
    if set(indexed) != {case["id"] for case in contract["cases"]}:
        raise ContractError("capture metadata does not contain exactly the contract cases")
    for case in contract["cases"]:
        entry = indexed[case["id"]]
        denied, evicted = _expected_ring_outcome(case["scenario"])
        frames = _require_int(entry.get(frames_field), f"capture {case['id']} frames")
        actual_denied = _require_int(
            entry.get(denied_field), f"capture {case['id']} denied")
        actual_evicted = _require_int(
            entry.get(evicted_field), f"capture {case['id']} evicted")
        if (entry.get(artifact_field) != case["artifact"]
                or frames != case["capture_frames"]
                or actual_denied != denied
                or actual_evicted != evicted):
            raise ContractError(f"capture metadata mismatch for {case['id']}")
        if engine == "unreal":
            voices = _require_int(entry.get("voices"), f"capture {case['id']} voices")
            if voices != len(case["voices"]):
                raise ContractError(f"Unreal voice count mismatch for {case['id']}")
    return path, hashlib.sha256(raw).hexdigest(), presentation_path


def seal_run(contract_path: Path, capture_root: Path, engine: str, run_id: str,
             output_path: Path) -> dict:
    contract, contract_digest = _load_contract_snapshot(contract_path)
    if engine not in ("directsound", "unreal"):
        raise ContractError("engine must be directsound or unreal")
    if not isinstance(run_id, str) or not run_id.strip():
        raise ContractError("run_id must be non-empty")
    if output_path.parent.resolve() != capture_root.resolve():
        raise ContractError("run manifest must be written at the capture root")
    conditions = contract["conditions"]
    channels = conditions["channels"]
    capture_metadata, capture_metadata_sha256, presentation_path = _validate_capture_metadata(
        contract, capture_root, engine, contract_digest)
    entries = {}
    for case in contract["cases"]:
        relative = Path(case["artifact"])
        artifact = capture_root / relative
        if not artifact.is_file():
            raise ContractError(f"missing capture artifact: {artifact}")
        size = artifact.stat().st_size
        if size % (channels * 4):
            raise ContractError(f"artifact is not interleaved float32 PCM: {artifact}")
        frames = size // (channels * 4)
        if frames != case["capture_frames"]:
            raise ContractError(
                f"{case['id']} frames={frames}, expected={case['capture_frames']}")
        samples = _load_f32(artifact, channels)
        peak, rms, channel_peaks = _capture_levels(samples, channels)
        if peak < CONTENT_FLOOR:
            raise ContractError(f"capture artifact is silent below -70 dBFS: {artifact}")
        if min(channel_peaks) <= 0.0:
            raise ContractError(f"capture artifact has an all-zero channel: {artifact}")
        entries[case["id"]] = {
            "artifact": relative.as_posix(),
            "channel_peaks": channel_peaks,
            "frames": frames,
            "peak": peak,
            "rms": rms,
            "sha256": _sha256(artifact),
        }
    manifest = {
        "schema": RUN_SCHEMA,
        "engine": engine,
        "run_id": run_id,
        "contract_sha256": contract_digest,
        "sample_rate": conditions["sample_rate"],
        "channels": channels,
        "capture_metadata_sha256": capture_metadata_sha256,
        "presentation_path": presentation_path,
        "cases": entries,
    }
    manifest_io.write_json_atomic(
        str(output_path), manifest, indent=2, encoding="ascii", newline="\n",
        trailing_newline=True, sort_keys=True, allow_nan=False)
    return manifest


def validate_run(contract_path: Path, run_manifest_path: Path) -> tuple[dict, dict, Path]:
    contract, contract_digest = _load_contract_snapshot(contract_path)
    run = _read_json(run_manifest_path)
    if run.get("schema") != RUN_SCHEMA:
        raise ContractError(f"run schema must be {RUN_SCHEMA}: {run_manifest_path}")
    if run.get("engine") not in ("directsound", "unreal"):
        raise ContractError(f"invalid run engine: {run_manifest_path}")
    if not isinstance(run.get("run_id"), str) or not run["run_id"].strip():
        raise ContractError(f"run_id must be non-empty: {run_manifest_path}")
    if run.get("contract_sha256") != contract_digest:
        raise ContractError(f"run was sealed against a different contract: {run_manifest_path}")
    conditions = contract["conditions"]
    if run.get("sample_rate") != conditions["sample_rate"] or run.get("channels") != conditions["channels"]:
        raise ContractError(f"run format differs from contract: {run_manifest_path}")
    capture_metadata, capture_metadata_sha256, presentation_path = _validate_capture_metadata(
        contract, run_manifest_path.parent, run["engine"], contract_digest)
    if (not capture_metadata.is_file()
            or run.get("capture_metadata_sha256") != capture_metadata_sha256):
        raise ContractError(f"run capture metadata is missing or changed: {run_manifest_path}")
    recorded_presentation_path = run.get("presentation_path")
    if (recorded_presentation_path is not None
            and recorded_presentation_path != presentation_path):
        raise ContractError(f"run presentation path differs from capture metadata: {run_manifest_path}")

    # v3 manifests sealed before P5 did not record this derived field. Their hashed
    # capture.json still determines the path, so retain read compatibility.
    if recorded_presentation_path is None:
        run["presentation_path"] = presentation_path
    entries = run.get("cases")
    if not isinstance(entries, dict) or set(entries) != {case["id"] for case in contract["cases"]}:
        raise ContractError(f"run does not contain exactly the contract cases: {run_manifest_path}")
    root = run_manifest_path.parent
    for case in contract["cases"]:
        entry = entries[case["id"]]
        if not isinstance(entry, dict):
            raise ContractError(f"bad run entry for {case['id']}")
        relative = _safe_artifact(entry.get("artifact"), f"run.{case['id']}.artifact")
        if relative != case["artifact"]:
            raise ContractError(f"artifact path mismatch for {case['id']}")
        artifact = root / relative
        if not artifact.is_file() or _sha256(artifact) != entry.get("sha256"):
            raise ContractError(f"missing or hash-mismatched artifact: {artifact}")
        if entry.get("frames") != case["capture_frames"]:
            raise ContractError(f"frame count mismatch for {case['id']}")
        samples = _load_f32(artifact, conditions["channels"])
        if len(samples) != case["capture_frames"]:
            raise ContractError(f"artifact length mismatch for {case['id']}: {artifact}")
        peak, rms, channel_peaks = _capture_levels(samples, conditions["channels"])
        recorded_peak = _require_number(entry.get("peak"), f"run.{case['id']}.peak")
        recorded_rms = _require_number(entry.get("rms"), f"run.{case['id']}.rms")
        recorded_channel_peaks = entry.get("channel_peaks")
        if not isinstance(recorded_channel_peaks, list) or len(recorded_channel_peaks) != conditions["channels"]:
            raise ContractError(f"invalid channel peak metadata for {case['id']}")
        recorded_channel_peaks = [
            _require_number(value, f"run.{case['id']}.channel_peaks[{index}]")
            for index, value in enumerate(recorded_channel_peaks)
        ]
        if (peak < CONTENT_FLOOR or min(channel_peaks) <= 0.0
                or not math.isclose(peak, recorded_peak, rel_tol=1.0e-12, abs_tol=1.0e-15)
                or not math.isclose(rms, recorded_rms, rel_tol=1.0e-12, abs_tol=1.0e-15)
                or any(not math.isclose(actual, recorded, rel_tol=1.0e-12, abs_tol=1.0e-15)
                       for actual, recorded in zip(channel_peaks, recorded_channel_peaks))):
            raise ContractError(f"artifact level metadata mismatch or silence for {case['id']}")
    return contract, run, root


def _channel(samples, channel: int):
    if _np is not None and isinstance(samples, _np.ndarray):
        return samples[:, channel]
    return [row[channel] for row in samples]


def _rms(values: Sequence[float]) -> float:
    if not len(values):
        return 0.0
    if _np is not None and isinstance(values, _np.ndarray):
        return float(_np.sqrt(_np.mean(values * values)))
    return math.sqrt(math.fsum(value * value for value in values) / len(values))


def _stable_bounds(values: Sequence[float], sample_rate: int) -> tuple[int, int]:
    hold = max(1, round(sample_rate * ONSET_HOLD_MS / 1000.0))
    if _np is not None and isinstance(values, _np.ndarray):
        energy = _np.convolve(values * values, _np.ones(hold) / hold, mode="valid")
        active = _np.flatnonzero(energy >= SILENCE_LINEAR * SILENCE_LINEAR)
        if not len(active):
            return len(values), -1
        return int(active[0]), int(active[-1] + hold - 1)
    if len(values) < hold:
        return (0, len(values) - 1) if _rms(values) >= SILENCE_LINEAR else (len(values), -1)
    total = math.fsum(value * value for value in values[:hold])
    threshold = SILENCE_LINEAR * SILENCE_LINEAR * hold
    first = None
    last = None
    for index in range(len(values) - hold + 1):
        if index:
            total += values[index + hold - 1] ** 2 - values[index - 1] ** 2
        if total >= threshold:
            first = index if first is None else first
            last = index + hold - 1
    return (len(values), -1) if first is None else (first, last)


def _overlap(a, b, lag: int):
    if lag >= 0:
        count = min(len(a) - lag, len(b))
        return a[lag:lag + max(0, count)], b[:max(0, count)]
    count = min(len(a), len(b) + lag)
    return a[:max(0, count)], b[-lag:-lag + max(0, count)]


def _normalized_dot(a, b) -> float:
    if not len(a) or len(a) != len(b):
        return -1.0
    if _np is not None and isinstance(a, _np.ndarray):
        denom = float(_np.sqrt(_np.dot(a, a) * _np.dot(b, b)))
        return float(_np.dot(a, b) / denom) if denom else -1.0
    aa = math.fsum(value * value for value in a)
    bb = math.fsum(value * value for value in b)
    denom = math.sqrt(aa * bb)
    return math.fsum(x * y for x, y in zip(a, b)) / denom if denom else -1.0


def _best_lag(a, b, center: int, radius: int) -> tuple[int, float]:
    if _np is not None and isinstance(a, _np.ndarray) and isinstance(b, _np.ndarray):
        low = max(center - radius, -len(b) + 1)
        high = min(center + radius, len(a) - 1)
        if low > high:
            return center, -1.0
        lags = _np.arange(low, high + 1, dtype=_np.int64)
        full_length = len(a) + len(b) - 1
        fft_size = 1 << (full_length - 1).bit_length()
        convolution = _np.fft.irfft(
            _np.fft.rfft(a, fft_size) * _np.fft.rfft(b[::-1], fft_size), fft_size)
        dots = convolution[len(b) - 1 + lags]

        a_start = _np.maximum(lags, 0)
        b_start = _np.maximum(-lags, 0)
        counts = _np.minimum(len(a) - a_start, len(b) - b_start)
        a_energy = _np.concatenate((_np.array([0.0]), _np.cumsum(a * a)))
        b_energy = _np.concatenate((_np.array([0.0]), _np.cumsum(b * b)))
        aa = a_energy[a_start + counts] - a_energy[a_start]
        bb = b_energy[b_start + counts] - b_energy[b_start]
        denom = _np.sqrt(aa * bb)
        correlations = _np.full(len(lags), -1.0)
        valid = denom > 0.0
        correlations[valid] = dots[valid] / denom[valid]
        max_correlation = float(_np.max(correlations))
        tied = _np.flatnonzero(correlations >= max_correlation - 1.0e-10)
        distances = _np.abs(lags[tied] - center)
        best = int(tied[int(_np.argmin(distances))])
        return int(lags[best]), float(correlations[best])

    best_lag = center
    best_corr = -2.0
    for lag in range(center - radius, center + radius + 1):
        left, right = _overlap(a, b, lag)
        corr = _normalized_dot(left, right)
        if corr > best_corr + 1.0e-10 or (
                abs(corr - best_corr) <= 1.0e-10
                and abs(lag - center) < abs(best_lag - center)):
            best_lag, best_corr = lag, corr
    return best_lag, best_corr


def _third_octave_levels(a, b, sample_rate: int) -> list[tuple[float, float]]:
    if _np is None or not isinstance(a, _np.ndarray) or len(a) < 8:
        return []
    size = 1 << (len(a) - 1).bit_length()
    window = _np.hanning(len(a))
    fa = _np.fft.rfft(a * window, size)
    fb = _np.fft.rfft(b * window, size)
    freqs = _np.fft.rfftfreq(size, 1.0 / sample_rate)
    results = []
    center = 100.0
    while center <= 12000.0 and center < sample_rate / 2.0:
        low = center / (2.0 ** (1.0 / 6.0))
        high = center * (2.0 ** (1.0 / 6.0))
        mask = (freqs >= low) & (freqs < high)
        ref = float(_np.sqrt(_np.sum(_np.abs(fb[mask]) ** 2)))
        cand = float(_np.sqrt(_np.sum(_np.abs(fa[mask]) ** 2)))
        if ref > SILENCE_LINEAR:
            deviation = 20.0 * math.log10(max(cand, 1.0e-30) / ref)
            results.append((center, deviation))
        center *= 2.0 ** (1.0 / 3.0)
    return results


@dataclass
class ChannelMetrics:
    onset_ms: float
    lag_ms: float
    correlation: float
    max_drift_ms: float
    worst_relative_error_db: float
    worst_silence_error_dbfs: float
    max_third_octave_deviation_db: float
    clip_count_difference_fraction: float
    passed: bool


def compare_channel(candidate, reference, sample_rate: int) -> ChannelMetrics:
    cand_start, cand_end = _stable_bounds(candidate, sample_rate)
    ref_start, ref_end = _stable_bounds(reference, sample_rate)
    if cand_end < cand_start or ref_end < ref_start:
        if not (cand_end < cand_start and ref_end < ref_start):
            return ChannelMetrics(0.0, 0.0, 0.0, 0.0, 300.0, 0.0, 0.0, 0.0, False)
        window = max(1, round(sample_rate * ANALYSIS_WINDOW_MS / 1000.0))
        worst_silence = -300.0
        for offset in range(0, len(reference), window):
            ref_window = reference[offset:offset + window]
            cand_window = candidate[offset:offset + len(ref_window)]
            if not len(ref_window):
                continue
            if _np is not None and isinstance(ref_window, _np.ndarray):
                error = cand_window - ref_window
            else:
                error = [x - y for x, y in zip(cand_window, ref_window)]
            absolute = 20.0 * math.log10(max(_rms(error), 1.0e-30))
            worst_silence = max(worst_silence, absolute)
        correlation = _normalized_dot(candidate, reference)
        if _np is not None and isinstance(candidate, _np.ndarray):
            cand_clips = int(_np.count_nonzero(_np.abs(candidate) >= 1.0))
            ref_clips = int(_np.count_nonzero(_np.abs(reference) >= 1.0))
        else:
            cand_clips = sum(abs(float(value)) >= 1.0 for value in candidate)
            ref_clips = sum(abs(float(value)) >= 1.0 for value in reference)
        clip_fraction = abs(cand_clips - ref_clips) / max(1, len(reference))
        passed = worst_silence <= SILENCE_DBFS and clip_fraction <= CLIP_COUNT_FRACTION
        return ChannelMetrics(0.0, 0.0, correlation, 0.0, -300.0,
                              worst_silence, 0.0, clip_fraction, passed)

    onset_frames = cand_start - ref_start
    onset_ms = 1000.0 * onset_frames / sample_rate
    search_radius = max(round(sample_rate * 0.010), abs(onset_frames) + round(sample_rate * 0.004))
    lag, correlation = _best_lag(candidate, reference, onset_frames, search_radius)
    aligned_cand, aligned_ref = _overlap(candidate, reference, lag)

    window = max(1, round(sample_rate * ANALYSIS_WINDOW_MS / 1000.0))
    worst_relative = -300.0
    worst_silence = -300.0
    max_drift_frames = 0
    for offset in range(0, len(aligned_ref), window):
        ref_window = aligned_ref[offset:offset + window]
        cand_window = aligned_cand[offset:offset + len(ref_window)]
        if not len(ref_window):
            continue
        if _np is not None and isinstance(ref_window, _np.ndarray):
            error = cand_window - ref_window
        else:
            error = [x - y for x, y in zip(cand_window, ref_window)]
        ref_rms = _rms(ref_window)
        error_rms = _rms(error)
        if ref_rms >= SILENCE_LINEAR:
            relative = 20.0 * math.log10(max(error_rms, 1.0e-30) / ref_rms)
            worst_relative = max(worst_relative, relative)
            local_radius = max(1, round(sample_rate * 0.002))
            # The full signals are already aligned at the global lag. Re-align each
            # non-silent 100 ms window around zero to expose clock-ratio drift that
            # one global cross-correlation would hide.
            local_lag, _ = _best_lag(cand_window, ref_window, 0, local_radius)
            max_drift_frames = max(max_drift_frames, abs(local_lag))
        else:
            absolute = 20.0 * math.log10(max(error_rms, 1.0e-30))
            worst_silence = max(worst_silence, absolute)

    bands = _third_octave_levels(aligned_cand, aligned_ref, sample_rate)
    max_band = max((abs(value) for _, value in bands), default=0.0)
    if _np is not None and isinstance(candidate, _np.ndarray):
        cand_clips = int(_np.count_nonzero(_np.abs(candidate) >= 1.0))
        ref_clips = int(_np.count_nonzero(_np.abs(reference) >= 1.0))
    else:
        cand_clips = sum(abs(float(value)) >= 1.0 for value in candidate)
        ref_clips = sum(abs(float(value)) >= 1.0 for value in reference)
    clip_fraction = abs(cand_clips - ref_clips) / max(1, len(reference))
    lag_ms = 1000.0 * lag / sample_rate
    drift_ms = 1000.0 * max_drift_frames / sample_rate
    passed = (
        abs(onset_ms) <= MAX_ONSET_MS
        and abs(lag_ms) <= MAX_LAG_MS
        and correlation >= MIN_CORRELATION
        and drift_ms <= MAX_DRIFT_MS
        and worst_relative <= RELATIVE_ERROR_DB
        and worst_silence <= SILENCE_DBFS
        and max_band <= THIRD_OCTAVE_DB
        and clip_fraction <= CLIP_COUNT_FRACTION
    )
    return ChannelMetrics(onset_ms, lag_ms, correlation, drift_ms, worst_relative,
                          worst_silence, max_band, clip_fraction, passed)


def compare_artifacts(candidate_path: Path, reference_path: Path, sample_rate: int,
                      channels: int) -> dict:
    if _sha256(candidate_path) == _sha256(reference_path):
        perfect = ChannelMetrics(0.0, 0.0, 1.0, 0.0, -300.0, -300.0, 0.0, 0.0, True)
        return {
            "passed": True,
            "channels": [perfect.__dict__.copy() for _ in range(channels)],
        }
    candidate = _load_f32(candidate_path, channels)
    reference = _load_f32(reference_path, channels)
    if len(candidate) != len(reference):
        raise ContractError(f"frame count differs: {candidate_path} vs {reference_path}")
    metrics = [compare_channel(_channel(candidate, channel), _channel(reference, channel), sample_rate)
               for channel in range(channels)]
    return {
        "passed": all(metric.passed for metric in metrics),
        "channels": [metric.__dict__ for metric in metrics],
    }


def compare_runs(
        contract_path: Path, run_paths: Sequence[Path], output_path: Path,
        *, write_report: bool = True) -> dict:
    if len(run_paths) != 4:
        raise ContractError("compare requires directsound-a, directsound-b, unreal-a, unreal-b")
    loaded = [validate_run(contract_path, path) for path in run_paths]
    contract = loaded[0][0]
    runs = [item[1] for item in loaded]
    roots = [item[2] for item in loaded]
    if [run.get("engine") for run in runs] != ["directsound", "directsound", "unreal", "unreal"]:
        raise ContractError("run order/engine mismatch")
    if runs[0]["run_id"] == runs[1]["run_id"] or runs[2]["run_id"] == runs[3]["run_id"]:
        raise ContractError("repeatability A/B runs must have distinct run_id values")
    unreal_presentation_paths = {run["presentation_path"] for run in runs[2:]}
    if len(unreal_presentation_paths) != 1:
        raise ContractError("Unreal repeatability runs use different presentation paths")
    unreal_presentation_path = next(iter(unreal_presentation_paths))
    cross_group = {
        PROVISIONAL_PRESENTATION_PATH: "cross_engine_provisional_harness_panner",
        P5_PANNER_MODEL_PATH: "cross_engine_shipped_faithful_panner_model",
    }.get(unreal_presentation_path)
    if cross_group is None:
        raise ContractError("unsupported Unreal presentation path")
    if _np is None:
        raise ContractError("numpy is required for the full third-octave conformance analysis")
    sample_rate = contract["conditions"]["sample_rate"]
    channels = contract["conditions"]["channels"]
    comparisons = {
        "directsound_repeatability": (0, 1, True),
        "unreal_repeatability": (2, 3, True),
        cross_group: (2, 0, False),
    }
    report_groups = {}
    gate_passed = True
    for name, (candidate_index, reference_index, gates_p3) in comparisons.items():
        cases = {}
        passed = True
        for case in contract["cases"]:
            case_id = case["id"]
            candidate = roots[candidate_index] / runs[candidate_index]["cases"][case_id]["artifact"]
            reference = roots[reference_index] / runs[reference_index]["cases"][case_id]["artifact"]
            result = compare_artifacts(candidate, reference, sample_rate, channels)
            cases[case_id] = result
            passed = passed and result["passed"]
        report_groups[name] = {"passed": passed, "gates_p3": gates_p3, "cases": cases}
        if gates_p3:
            gate_passed = gate_passed and passed
    report = {
        "schema": REPORT_SCHEMA,
        "contract_sha256": runs[0]["contract_sha256"],
        "p3_repeatability_passed": gate_passed,
        "cross_engine_certification_ready": False,
        "run_presentation_paths": [
            {
                "engine": run["engine"],
                "run_id": run["run_id"],
                "presentation_path": run["presentation_path"],
            }
            for run in runs
        ],
        "comparisons": report_groups,
    }
    if write_report:
        manifest_io.write_json_atomic(
            str(output_path), report, indent=2, encoding="ascii", newline="\n",
            trailing_newline=True, sort_keys=True, allow_nan=False)
    return report


def certify_p5_runs(contract_path: Path, run_paths: Sequence[Path], output_path: Path) -> dict:
    """Evaluate complete P5 panner-model runs against the frozen DirectSound references."""
    if len(run_paths) != 4:
        raise ContractError("P5 certification requires two DirectSound and two Unreal runs")
    unreal_paths = {
        validate_run(contract_path, path)[1].get("presentation_path") for path in run_paths[2:]
    }
    if unreal_paths != {P5_PANNER_MODEL_PATH}:
        raise ContractError("P5 evaluation requires two shipped Faithful panner-model runs")

    # Validate P5-only provenance before comparing or writing anything. A caller must
    # never receive a plausible provisional report from a rejected P5 request.
    report = compare_runs(contract_path, run_paths, output_path, write_report=False)
    model_comparison = report["comparisons"]["cross_engine_shipped_faithful_panner_model"]
    model_comparison["gates_p5"] = True
    thresholds_passed = model_comparison["passed"]
    repeatability_passed = report["p3_repeatability_passed"]
    report["p5_thresholds_passed"] = thresholds_passed
    report["p5_certification_passed"] = False
    report["cross_engine_certification_ready"] = False
    report["p5_outcome"] = (
        "model_cannot_certify_pass" if thresholds_passed else "p5f_required")
    report["p5_failure_classes"] = (
        [] if thresholds_passed else ["waveform_threshold_miss"])
    report["p5_blockers"] = [
        "the deterministic NRT backend cannot execute the spatialized procedural source; "
        "this exact built-in-panner model cannot certify a passing shipped path",
    ]
    if not repeatability_passed:
        report["p5_failure_classes"].append("repeatability_failure")
    manifest_io.write_json_atomic(
        str(output_path), report, indent=2, encoding="ascii", newline="\n",
        trailing_newline=True, sort_keys=True, allow_nan=False)
    return report


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    validate = sub.add_parser("validate-contract")
    validate.add_argument("contract", type=Path)
    seal = sub.add_parser("seal-run")
    seal.add_argument("contract", type=Path)
    seal.add_argument("capture_root", type=Path)
    seal.add_argument("engine", choices=("directsound", "unreal"))
    seal.add_argument("run_id")
    seal.add_argument("output", type=Path)
    compare = sub.add_parser("compare")
    compare.add_argument("contract", type=Path)
    compare.add_argument("directsound_a", type=Path)
    compare.add_argument("directsound_b", type=Path)
    compare.add_argument("unreal_a", type=Path)
    compare.add_argument("unreal_b", type=Path)
    compare.add_argument("output", type=Path)
    certify = sub.add_parser("certify-p5")
    certify.add_argument("contract", type=Path)
    certify.add_argument("directsound_a", type=Path)
    certify.add_argument("directsound_b", type=Path)
    certify.add_argument("unreal_a", type=Path)
    certify.add_argument("unreal_b", type=Path)
    certify.add_argument("output", type=Path)
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = _parser().parse_args(argv)
    try:
        if args.command == "validate-contract":
            contract = validate_contract(args.contract)
            print(f"audio conformance contract OK: {len(contract['cases'])} cases")
        elif args.command == "seal-run":
            manifest = seal_run(args.contract, args.capture_root, args.engine, args.run_id, args.output)
            print(f"sealed {len(manifest['cases'])} cases -> {args.output}")
        elif args.command == "compare":
            report = compare_runs(args.contract,
                                  (args.directsound_a, args.directsound_b,
                                   args.unreal_a, args.unreal_b), args.output)
            print(f"P3 repeatability: {'PASS' if report['p3_repeatability_passed'] else 'FAIL'}")
            return 0 if report["p3_repeatability_passed"] else 1
        else:
            report = certify_p5_runs(args.contract,
                                     (args.directsound_a, args.directsound_b,
                                      args.unreal_a, args.unreal_b), args.output)
            verdict = "PASS" if report["p5_certification_passed"] else "FAIL"
            print(f"P5 certification: {verdict} ({report['p5_outcome']})")
            return 0 if report["p5_certification_passed"] else 1
    except ContractError as exc:
        print(f"audio conformance error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
