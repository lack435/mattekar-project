#!/usr/bin/env python3
"""Freeze the ADR 0025 24-DID corpus and 648-cell capture contract."""

from __future__ import annotations

import argparse
import math
import re
import sys
from collections import defaultdict
from pathlib import Path
from typing import Sequence

from tools.harness import audio_conformance

_REPO = Path(__file__).resolve().parents[2]
_UE_TOOLS = str(_REPO / "ue" / "Tools")
sys.path.insert(0, _UE_TOOLS)
try:
    import manifest_io
    import sound_manifest
finally:
    sys.path.remove(_UE_TOOLS)


EXPECTED_WAVES = 786
CORPUS_SIZE = 24
SAMPLE_RATE = 48000
CHANNELS = 2
QUANTUM_FRAMES = 1024
TAIL_QUANTA = 2
_SHA256_RE = re.compile(r"^[0-9a-f]{64}$")


class ContractGenerationError(ValueError):
    pass


def _read_manifest(path: Path) -> dict:
    try:
        root = sound_manifest.load_frozen_sound_manifest(path)
    except sound_manifest.SoundManifestError as exc:
        raise ContractGenerationError(f"invalid sound export: {exc}") from exc
    if not isinstance(root, dict) or root.get("schema_version") != 1:
        raise ContractGenerationError("sound manifest must use datpipe schema_version 1")
    waves = root.get("waves")
    if not isinstance(waves, dict) or len(waves) != EXPECTED_WAVES:
        raise ContractGenerationError(f"sound manifest must contain exactly {EXPECTED_WAVES} waves")
    try:
        sound_manifest.validate_sound_manifest(root, path.parent, expected_count=EXPECTED_WAVES)
    except sound_manifest.SoundManifestError as exc:
        raise ContractGenerationError(f"invalid sound export: {exc}") from exc
    return root


def _normalized_waves(root: dict) -> list[dict]:
    normalized = []
    for did, value in root["waves"].items():
        if not isinstance(value, dict) or value.get("did") != did:
            raise ContractGenerationError(f"malformed Wave record {did}")
        if not audio_conformance.DID_RE.fullmatch(did):
            raise ContractGenerationError(f"invalid Wave DID {did}")
        if value.get("pcm_exported") is not True:
            raise ContractGenerationError(f"Wave {did} is not PCM-renderable")
        file_name = value.get("file")
        if not isinstance(file_name, str) or not file_name.endswith(".wav"):
            raise ContractGenerationError(f"Wave {did} has no PCM WAV artifact")
        try:
            format_tag = value["format_tag"]
            sample_rate = value["sample_rate"]
            channels = value["channels"]
            duration_value = value["duration_s"]
            exported_sha256 = value["exported_sha256"]
        except KeyError as exc:
            raise ContractGenerationError(f"Wave {did} has incomplete format metadata") from exc
        if (isinstance(format_tag, bool) or not isinstance(format_tag, int)
                or isinstance(sample_rate, bool) or not isinstance(sample_rate, int)
                or isinstance(channels, bool) or not isinstance(channels, int)
                or isinstance(duration_value, bool)
                or not isinstance(duration_value, (int, float))):
            raise ContractGenerationError(f"Wave {did} has invalid format metadata types")
        duration = float(duration_value)
        if (format_tag <= 0 or sample_rate <= 0 or channels not in (1, 2)
                or not math.isfinite(duration) or duration <= 0.0):
            raise ContractGenerationError(f"Wave {did} has invalid format metadata")
        if not isinstance(exported_sha256, str) or not _SHA256_RE.fullmatch(exported_sha256):
            raise ContractGenerationError(f"Wave {did} has invalid exported WAV SHA-256")
        normalized.append({
            "did": did,
            "format_tag": format_tag,
            "sample_rate": sample_rate,
            "channels": channels,
            "duration_s": duration,
            "exported_sha256": exported_sha256,
        })
    normalized.sort(key=lambda wave: wave["did"])
    return normalized


def select_corpus(root: dict) -> list[str]:
    """Apply ADR section 7's population-ordered stratum round robin."""
    waves = _normalized_waves(root)
    duration_order = sorted(waves, key=lambda wave: (wave["duration_s"], wave["did"]))
    duration_quartile = {
        wave["did"]: min(3, index * 4 // len(duration_order))
        for index, wave in enumerate(duration_order)
    }
    strata: dict[tuple[int, int, int, int], list[str]] = defaultdict(list)
    for wave in waves:
        key = (
            wave["format_tag"], wave["sample_rate"], wave["channels"],
            duration_quartile[wave["did"]],
        )
        strata[key].append(wave["did"])
    ordered = sorted(strata.values(), key=lambda dids: (-len(dids), dids[0]))
    corpus = []
    round_index = 0
    while len(corpus) < CORPUS_SIZE:
        added = False
        for dids in ordered:
            if round_index < len(dids):
                corpus.append(dids[round_index])
                added = True
                if len(corpus) == CORPUS_SIZE:
                    break
        if not added:
            raise ContractGenerationError("strata exhausted before the corpus reached 24 DIDs")
        round_index += 1
    return corpus


def _case_id(did: str, pan: int, gain: int, scenario: str) -> str:
    return f"{did[2:]}_p{pan:+05d}_g{gain:+05d}_{scenario}".replace("+", "p").replace("-", "m")


def build_contract(root: dict, endpoint: str, endpoint_id: str,
                   endpoint_native_format: str, directsound_resampler: str,
                   unreal_resampler: str) -> dict:
    for label, value in (("endpoint", endpoint), ("endpoint_id", endpoint_id),
                         ("endpoint_native_format", endpoint_native_format),
                         ("directsound_resampler", directsound_resampler),
                         ("unreal_resampler", unreal_resampler)):
        if not value.strip():
            raise ContractGenerationError(f"{label} must be non-empty")
    waves = {wave["did"]: wave for wave in _normalized_waves(root)}
    corpus = select_corpus(root)
    cases = []
    for did in corpus:
        source_frames = math.ceil(waves[did]["duration_s"] * SAMPLE_RATE)
        capture_frames = math.ceil(
            (QUANTUM_FRAMES + source_frames + TAIL_QUANTA * QUANTUM_FRAMES) / QUANTUM_FRAMES
        ) * QUANTUM_FRAMES
        for pan in audio_conformance.PANS:
            for gain in audio_conformance.GAINS:
                for scenario, voice_count in audio_conformance.SCENARIO_VOICES.items():
                    case_id = _case_id(did, pan, gain, scenario)
                    voices = [{
                        "did": did,
                        "pan": pan,
                        "gain": gain,
                        "ring_priority": float(index % 4),
                        "start_frame": QUANTUM_FRAMES,
                    } for index in range(voice_count)]
                    cases.append({
                        "id": case_id,
                        "artifact": f"cases/{case_id}.f32le",
                        "primary_did": did,
                        "pan": pan,
                        "gain": gain,
                        "scenario": scenario,
                        "capture_frames": capture_frames,
                        "voices": voices,
                    })
    return {
        "schema": audio_conformance.CONTRACT_SCHEMA,
        "conditions": {
            "endpoint": endpoint,
            "endpoint_id": endpoint_id,
            "endpoint_native_format": endpoint_native_format,
            "sample_rate": SAMPLE_RATE,
            "channels": CHANNELS,
            "sample_format": "float32le",
            "channel_layout": "stereo-fl-fr",
            "render_quantum_frames": QUANTUM_FRAMES,
            "directsound_resampler": directsound_resampler,
            "unreal_resampler": unreal_resampler,
            "endpoint_master_volume": 1.0,
            "system_effects": False,
            "system_effects_probe":
                "Disable_SysFx=absent; Default=[Other]; Raw=[Other]",
            "spatial_processing": False,
            "normalization": False,
        },
        "corpus": corpus,
        "corpus_wav_sha256": {
            did: waves[did]["exported_sha256"] for did in corpus
        },
        "cases": cases,
    }


def generate(manifest_path: Path, output_path: Path, endpoint: str, endpoint_id: str,
             endpoint_native_format: str, directsound_resampler: str,
             unreal_resampler: str) -> dict:
    contract = build_contract(
        _read_manifest(manifest_path), endpoint, endpoint_id, endpoint_native_format,
        directsound_resampler, unreal_resampler)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_io.write_json_atomic(
        str(output_path), contract, indent=2, encoding="ascii", newline="\n",
        trailing_newline=True, sort_keys=False, allow_nan=False)
    audio_conformance.validate_contract(output_path)
    return contract


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--endpoint", required=True)
    parser.add_argument("--endpoint-id", required=True)
    parser.add_argument("--endpoint-native-format", required=True)
    parser.add_argument("--directsound-resampler", required=True)
    parser.add_argument("--unreal-resampler", required=True)
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = _parser().parse_args(argv)
    try:
        contract = generate(
            args.manifest, args.output, args.endpoint, args.endpoint_id,
            args.endpoint_native_format,
            args.directsound_resampler, args.unreal_resampler)
    except (ContractGenerationError, audio_conformance.ContractError) as exc:
        print(f"audio contract error: {exc}", file=sys.stderr)
        return 2
    print(f"froze {len(contract['corpus'])} DIDs and {len(contract['cases'])} cases -> {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
