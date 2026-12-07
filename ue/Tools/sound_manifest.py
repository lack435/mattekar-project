"""Strict validation for ADR 0025's datpipe sound export."""

from __future__ import annotations

import hashlib
import json
import math
import os
import re
import wave
from decimal import Decimal, ROUND_HALF_EVEN


EXPECTED_WAVE_COUNT = 786
FROZEN_SOUND_MANIFEST_SHA256 = "0b64d78684e3688aaa2d1bcd72f9538267fe36d0a3d7a63a094a1c7b41852180"
_DID_RE = re.compile(r"^0x0A[0-9A-F]{6}$")
_SHA256_RE = re.compile(r"^[0-9a-f]{64}$")


class SoundManifestError(ValueError):
    pass


def _require_int(value, field):
    if isinstance(value, bool) or not isinstance(value, int) or value < 0:
        raise SoundManifestError(f"{field} must be a nonnegative integer")
    return value


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def require_frozen_sound_manifest(path, expected_sha256=FROZEN_SOUND_MANIFEST_SHA256):
    try:
        with open(path, "rb") as handle:
            raw = handle.read()
    except OSError as exc:
        raise SoundManifestError(f"cannot read sound manifest {path}: {exc}") from exc
    if hashlib.sha256(raw).hexdigest() != expected_sha256:
        raise SoundManifestError(
            f"sound manifest must match frozen SHA-256 {expected_sha256}")
    return raw


def load_frozen_sound_manifest(path, expected_sha256=FROZEN_SOUND_MANIFEST_SHA256):
    raw = require_frozen_sound_manifest(path, expected_sha256)
    def reject_constant(value):
        raise ValueError(f"non-finite JSON number {value}")
    try:
        return json.loads(raw.decode("ascii"), parse_constant=reject_constant)
    except (UnicodeError, ValueError) as exc:
        raise SoundManifestError(f"sound manifest is not strict ASCII JSON: {exc}") from exc


def _rounded_duration(frames, sample_rate):
    return (Decimal(frames) / Decimal(sample_rate)).quantize(
        Decimal("0.0001"), rounding=ROUND_HALF_EVEN)


def validate_sound_manifest(document, source_root, expected_count=EXPECTED_WAVE_COUNT):
    """Validate counters, identity, safe paths, and every exported WAV hash."""
    if not isinstance(document, dict):
        raise SoundManifestError("manifest root must be an object")
    if document.get("generator") != "datpipe" or document.get("schema_version") != 1:
        raise SoundManifestError("manifest must be datpipe schema_version 1")
    if (document.get("source") != "client_portal.dat 0x0A Wave records"
            or document.get("sounds_dir") != "sounds"):
        raise SoundManifestError("manifest source or sounds_dir is not canonical")

    waves = document.get("waves")
    if not isinstance(waves, dict):
        raise SoundManifestError("waves must be an object")
    counters = {
        name: _require_int(document.get(name), name)
        for name in (
              "wave_count", "pcm_count", "pcm_exported_count", "mp3_count",
              "mp3_decoded_count", "source_pcm_count", "other_codec_count",
              "malformed_header_count",
        )
    }
    if counters["wave_count"] != expected_count or len(waves) != expected_count:
        raise SoundManifestError(
            f"wave_count {counters['wave_count']} (entries {len(waves)}) != expected {expected_count}")
    if (counters["pcm_count"] + counters["mp3_count"]
            + counters["other_codec_count"] + counters["malformed_header_count"]
            != counters["wave_count"]):
        raise SoundManifestError("source codec counters do not sum to wave_count")
    if counters["mp3_decoded_count"] != counters["mp3_count"]:
        raise SoundManifestError("not every MP3 source was decoded")
    if counters["source_pcm_count"] != counters["pcm_count"]:
        raise SoundManifestError("source PCM counters disagree")
    if (counters["pcm_exported_count"]
            != counters["pcm_count"] + counters["mp3_decoded_count"]):
        raise SoundManifestError("PCM export counters disagree")
    if (counters["pcm_exported_count"] != counters["wave_count"]
            or counters["other_codec_count"] or counters["malformed_header_count"]):
        raise SoundManifestError("manifest is not wholly PCM-renderable")

    validated = []
    for did in sorted(waves):
        record = waves[did]
        if not _DID_RE.fullmatch(did):
            raise SoundManifestError(f"invalid Wave DID key: {did}")
        if not isinstance(record, dict) or record.get("did") != did:
            raise SoundManifestError(f"Wave record identity mismatch: {did}")
        if record.get("pcm_exported") is not True:
            raise SoundManifestError(f"Wave {did} is not explicitly PCM-exported")
        codec = record.get("codec")
        if codec not in ("pcm", "mp3-decoded"):
            raise SoundManifestError(f"Wave {did} has invalid PCM codec classification")
        format_tag = _require_int(record.get("format_tag"), f"Wave {did} format_tag")
        if codec == "pcm" and format_tag != 1:
            raise SoundManifestError(f"PCM Wave {did} must have WAVE_FORMAT_PCM tag 1")
        if codec == "mp3-decoded" and format_tag != 0x55:
            raise SoundManifestError(f"MP3 Wave {did} must have WAVE_FORMAT_MPEGLAYER3 tag 0x55")
        source_channels = _require_int(record.get("channels"), f"Wave {did} channels")
        source_rate = _require_int(record.get("sample_rate"), f"Wave {did} sample_rate")
        source_bits = _require_int(
            record.get("bits_per_sample"), f"Wave {did} bits_per_sample")
        source_block_align = _require_int(
            record.get("block_align"), f"Wave {did} block_align")
        source_avg_bytes = _require_int(
            record.get("avg_bytes_per_sec"), f"Wave {did} avg_bytes_per_sec")
        source_header_bytes = _require_int(
            record.get("header_bytes"), f"Wave {did} header_bytes")
        source_data_bytes = _require_int(
            record.get("data_bytes"), f"Wave {did} data_bytes")
        if (source_channels not in (1, 2) or source_rate <= 0 or source_block_align <= 0
                or source_avg_bytes <= 0 or source_header_bytes < 16 or source_data_bytes <= 0):
            raise SoundManifestError(f"Wave {did} has invalid source format metadata")
        expected_file = f"sounds/{did[2:]}.wav"
        if record.get("file") != expected_file:
            raise SoundManifestError(f"Wave {did} must use canonical file {expected_file}")
        source_hash = record.get("sha256")
        exported_hash = record.get("exported_sha256")
        if not isinstance(source_hash, str) or not _SHA256_RE.fullmatch(source_hash):
            raise SoundManifestError(f"Wave {did} has invalid source SHA-256")
        if not isinstance(exported_hash, str) or not _SHA256_RE.fullmatch(exported_hash):
            raise SoundManifestError(f"Wave {did} has invalid exported SHA-256")
        decoded_hash = record.get("decoded_sha256")
        if codec == "mp3-decoded":
            if (not isinstance(decoded_hash, str)
                    or not _SHA256_RE.fullmatch(decoded_hash)
                    or decoded_hash != exported_hash):
                raise SoundManifestError(
                    f"Wave {did} decoded SHA-256 must match exported SHA-256")
            decoded_channels = _require_int(
                record.get("decoded_channels"), f"Wave {did} decoded_channels")
            decoded_rate = _require_int(
                record.get("decoded_sample_rate"), f"Wave {did} decoded_sample_rate")
            decoded_bits = _require_int(
                record.get("decoded_bits_per_sample"), f"Wave {did} decoded_bits_per_sample")
            decoded_frames = _require_int(
                record.get("decoded_frames"), f"Wave {did} decoded_frames")
            if (decoded_channels not in (1, 2) or decoded_rate <= 0 or decoded_bits != 16
                    or decoded_frames <= 0):
                raise SoundManifestError(f"Wave {did} has invalid decoded PCM metadata")
        elif decoded_hash is not None:
            raise SoundManifestError(f"PCM Wave {did} must not have decoded_sha256")
        path = os.path.join(source_root, *expected_file.split("/"))
        if not os.path.isfile(path):
            raise SoundManifestError(f"Wave {did} is missing exported WAV {path}")
        if _sha256(path) != exported_hash:
            raise SoundManifestError(f"Wave {did} exported WAV hash mismatch")
        try:
            with wave.open(path, "rb") as exported_wave:
                actual_channels = exported_wave.getnchannels()
                actual_rate = exported_wave.getframerate()
                actual_bits = exported_wave.getsampwidth() * 8
                actual_frames = exported_wave.getnframes()
                actual_compression = exported_wave.getcomptype()
        except (EOFError, wave.Error) as exc:
            raise SoundManifestError(f"Wave {did} exported file is not valid PCM WAV") from exc
        if actual_compression != "NONE":
            raise SoundManifestError(f"Wave {did} exported WAV is compressed")
        if codec == "pcm":
            expected_channels = source_channels
            expected_rate = source_rate
            expected_bits = source_bits
            expected_block_align = expected_channels * expected_bits // 8
            if (expected_bits not in (8, 16, 24, 32)
                    or expected_bits % 8 != 0
                    or source_block_align != expected_block_align
                    or source_avg_bytes != expected_rate * expected_block_align
                    or source_data_bytes % expected_block_align != 0):
                raise SoundManifestError(f"Wave {did} has invalid source PCM metadata")
            expected_frames = source_data_bytes // expected_block_align
        else:
            if source_bits != 0:
                raise SoundManifestError(f"MP3 Wave {did} must report zero source PCM bit depth")
            expected_channels = decoded_channels
            expected_rate = decoded_rate
            expected_bits = decoded_bits
            expected_frames = decoded_frames
        if ((actual_channels, actual_rate, actual_bits, actual_frames)
                != (expected_channels, expected_rate, expected_bits, expected_frames)):
            raise SoundManifestError(f"Wave {did} exported WAV metadata mismatch")
        duration = record.get("duration_s")
        if (isinstance(duration, bool) or not isinstance(duration, (int, float))
                or not math.isfinite(float(duration)) or record.get("duration_exact") is not True
                or Decimal(str(duration)) != _rounded_duration(actual_frames, actual_rate)):
            raise SoundManifestError(f"Wave {did} duration metadata mismatch")
        validated.append((did, record))
    return validated
