"""Per-step datpipe output equivalence table for release-time export cache reuse (#9913).

At release time, ``tools/compare_datpipe_outputs.py`` runs the previous and new ``datpipe``
binaries on each known DAT set, compares every step's outputs byte-for-byte, and writes
``datpipe/datpipe.step-equivalence.v1.json`` into the bundle beside ``datpipe.exe`` and
``datpipe.source-fingerprint.txt``.

At player update time, every lookup fails closed:
- The table's ``datpipe_source_fingerprint`` must match the bundle's published
  ``datpipe.source-fingerprint.txt`` byte-for-byte.
- The player's exact 64-hex DAT content fingerprint (including any active overlay) must appear
  in ``dat_sets``; uncompared DATs and overlays always export fresh.
- Each step's ``command_sha256`` (portable command + step version) and ``inputs_sha256`` must
  match the compared entry; any changed flag, version, static input, or upstream output misses.
- Each step's ``outputs_sha256`` pins the exact output digests that the new ``datpipe`` produced,
  verified against the player's cached files before a cache hit is accepted.
"""

from __future__ import annotations

import hashlib
import json
import os
import stat
from pathlib import Path

from tools.rendition import strict_json
from tools.rendition.cookless_export_cache_v1 import (
    DATPIPE_SOURCE_FINGERPRINT_NAME,
    RETAIL_DAT_CONTENT,
    RETAIL_OUTPUT_UNCHANGED_FROM,
    _source_key,
)

STEP_EQUIVALENCE_NAME = "datpipe.step-equivalence.v1.json"
STEP_EQUIVALENCE_SCHEMA = "mattekar.datpipe-step-equivalence.v1"
REPO_STEP_EQUIVALENCE_PATH = Path("tools") / "product_data" / "datpipe-step-equivalence-v1.json"
MAP_SOURCE_IDENTITY_STEP = "map source identity"
BUILDING_FOOTPRINTS_STEP = "building footprints"
VIRTUAL_MAP_SOURCE_COMMAND = ("{repo}/datpipe/datpipe.exe", "--dat", "{dat}", "map-source-identity")
VIRTUAL_FOOTPRINTS_ARGS = ("export-building-footprints", "--out", "{work}")
VIRTUAL_FOOTPRINTS_COMMAND = ("{repo}/datpipe/datpipe.exe", "--dat", "{dat}", *VIRTUAL_FOOTPRINTS_ARGS)
_MAX_TABLE_BYTES = 2 * 1024 * 1024


def _is_hex64(value: object) -> bool:
    return (isinstance(value, str) and len(value) == 64
            and all(ch in "0123456789abcdef" for ch in value))


def _is_redirect(path: Path) -> bool:
    try:
        st = os.lstat(path)
    except OSError:
        return False
    return (stat.S_ISLNK(st.st_mode)
            or bool(getattr(st, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT))


def step_command_sha256(portable_command: list[str] | tuple[str, ...], version: int = 1) -> str:
    """Stable hash of a step's portable command line and schema version."""
    model = {"command": list(portable_command), "version": int(version)}
    raw = json.dumps(model, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return hashlib.sha256(raw).hexdigest()


def virtual_command_sha256(command: list[str] | tuple[str, ...], *,
                           overlay: bool = False, version: int = 1) -> str:
    """Stable hash of a virtual datpipe step's portable command line (including overlay state)."""
    tokens = list(command)
    if overlay:
        tokens.extend(["--dat-overlay", "{overlay}"])
    return step_command_sha256(tokens, version)


def portable_output_name(path: Path, loose_root: Path, source_dir: Path) -> str:
    """Machine-independent relative key for an export step output file."""
    resolved = Path(path)
    for root, prefix in ((Path(loose_root), "{loose}"), (Path(source_dir), "{source}")):
        try:
            rel = resolved.relative_to(root).as_posix()
            return f"{prefix}/{rel}"
        except ValueError:
            continue
    return resolved.name


def raw_published_source_fingerprint(published: Path) -> str | None:
    """Return the raw 64-hex datpipe source fingerprint beside ``published``, or None."""
    sidecar = Path(published).parent / DATPIPE_SOURCE_FINGERPRINT_NAME
    if _is_redirect(sidecar):
        return None
    try:
        value = sidecar.read_text(encoding="ascii").strip()
    except (OSError, UnicodeDecodeError):
        return None
    return value if _is_hex64(value) else None


def _validate_step_entry(entry: object) -> dict | None:
    if not isinstance(entry, dict):
        return None
    canonical = entry.get("canonical_source_fingerprint")
    command_sha = entry.get("command_sha256")
    inputs_sha = entry.get("inputs_sha256")
    outputs = entry.get("outputs_sha256")
    if (not _is_hex64(canonical) or not _is_hex64(command_sha)
            or (inputs_sha is not None and not _is_hex64(inputs_sha))
            or not isinstance(outputs, dict) or not outputs):
        return None
    clean_outputs = {}
    for name, digest in outputs.items():
        if not isinstance(name, str) or not name or not _is_hex64(digest):
            return None
        clean_outputs[name] = digest
    return {
        "canonical_source_fingerprint": canonical,
        "command_sha256": command_sha,
        "inputs_sha256": inputs_sha,
        "outputs_sha256": clean_outputs,
    }


def load_table(path: Path, *, expected_source_fingerprint: str | None = None) -> dict | None:
    """Load and strictly validate a step-equivalence table; return None on any mismatch or error."""
    table_path = Path(path)
    if _is_redirect(table_path):
        return None
    try:
        with table_path.open("rb") as handle:
            data = handle.read(_MAX_TABLE_BYTES + 1)
    except OSError:
        return None
    if len(data) > _MAX_TABLE_BYTES:
        return None
    try:
        raw = strict_json.loads(data, max_bytes=_MAX_TABLE_BYTES)
    except (ValueError, KeyError):
        return None
    if not isinstance(raw, dict) or raw.get("schema") != STEP_EQUIVALENCE_SCHEMA:
        return None
    source_fp = raw.get("datpipe_source_fingerprint")
    if not _is_hex64(source_fp):
        return None
    if expected_source_fingerprint is not None and source_fp != expected_source_fingerprint:
        return None
    raw_sets = raw.get("dat_sets")
    if not isinstance(raw_sets, dict):
        return None
    dat_sets = {}
    for dat_content, dat_entry in raw_sets.items():
        if not _is_hex64(dat_content) or not isinstance(dat_entry, dict):
            return None
        label = dat_entry.get("label")
        steps_raw = dat_entry.get("steps")
        if not isinstance(label, str) or not label or not isinstance(steps_raw, dict):
            return None
        clean_steps = {}
        for step_label, step_entry in steps_raw.items():
            if not isinstance(step_label, str) or not step_label:
                return None
            validated = _validate_step_entry(step_entry)
            if validated is None:
                return None
            clean_steps[step_label] = validated
        dat_sets[dat_content] = {"label": label, "steps": clean_steps}
    return {
        "schema": STEP_EQUIVALENCE_SCHEMA,
        "datpipe_source_fingerprint": source_fp,
        "dat_sets": dat_sets,
    }


def load_for_published_datpipe(published: Path) -> dict | None:
    """Load the step-equivalence table beside ``published`` if it matches its source fingerprint."""
    published = Path(published)
    if not published.is_file():
        return None
    raw_fp = raw_published_source_fingerprint(published)
    if raw_fp is None:
        return None
    siblings = [path for path in published.parent.iterdir()
                if path.is_file() and path != published
                and path.name != STEP_EQUIVALENCE_NAME
                and path.suffix.lower() in {".dll", ".json"}]
    if siblings:
        return None
    table_path = published.parent / STEP_EQUIVALENCE_NAME
    if not table_path.is_file():
        return None
    return load_table(table_path, expected_source_fingerprint=raw_fp)


def resolve_step(table: dict | None, dat_content: str, label: str, *,
                 command_sha256: str, inputs_sha256: str | None,
                 ) -> tuple[str, dict[str, bytes]] | None:
    """Resolve ``(effective_datpipe_key, expected_outputs_sha256_bytes)`` for one step, or None."""
    if table is None or not _is_hex64(dat_content):
        return None
    dat_entry = table["dat_sets"].get(dat_content)
    if dat_entry is None:
        return None
    step_entry = dat_entry["steps"].get(label)
    if step_entry is None:
        return None
    if step_entry["command_sha256"] != command_sha256:
        return None
    if step_entry["inputs_sha256"] != inputs_sha256:
        return None
    expected_bytes = {name: bytes.fromhex(digest) for name, digest in step_entry["outputs_sha256"].items()}
    return _source_key(step_entry["canonical_source_fingerprint"]), expected_bytes


def resolve_virtual_step(table: dict | None, dat_content: str, label: str, *,
                         command_sha256: str) -> str | None:
    """Resolve the effective 64-hex cache identity for a non-cookless virtual step (e.g. map
    source identity or building footprints), or None if uncompared or mismatched.

    Binds ``canonical_source_fingerprint``, ``command_sha256``, and ``outputs_sha256`` so that a
    virtual command or output change always invalidates the cache even when the datpipe source
    fingerprint stays the same."""
    if table is None or not _is_hex64(dat_content) or not _is_hex64(command_sha256):
        return None
    dat_entry = table["dat_sets"].get(dat_content)
    if dat_entry is None:
        return None
    step_entry = dat_entry["steps"].get(label)
    if step_entry is None:
        return None
    if step_entry["command_sha256"] != command_sha256:
        return None
    identity = {
        "schema": "mattekar.virtual-step-key.v1",
        "label": label,
        "canonical_source_fingerprint": step_entry["canonical_source_fingerprint"],
        "command_sha256": step_entry["command_sha256"],
        "outputs_sha256": dict(sorted(step_entry["outputs_sha256"].items())),
    }
    raw = json.dumps(identity, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return hashlib.sha256(raw).hexdigest()


def build_table(new_source_fp: str, dat_sets: dict[str, dict]) -> dict:
    if not _is_hex64(new_source_fp):
        raise ValueError("new_source_fp must be 64 lowercase hex characters")
    return {
        "schema": STEP_EQUIVALENCE_SCHEMA,
        "datpipe_source_fingerprint": new_source_fp,
        "dat_sets": dat_sets,
    }


def merge_step_entry(*, new_source_fp: str, prev_source_fp: str | None,
                     prev_table_entry: dict | None, new_record: dict,
                     prev_record: dict | None, dat_content: str) -> tuple[dict, bool, str]:
    """Compare one step's new outputs against the previous release and extend the chain safely.

    Returns ``(table_entry, reused_previous, reason)``. An entry inherits an earlier canonical
    source fingerprint ONLY when command, inputs, and every output file's SHA-256 match
    byte-for-byte; otherwise it starts a fresh chain at ``new_source_fp``."""
    base_entry = {
        "canonical_source_fingerprint": new_source_fp,
        "command_sha256": new_record["command_sha256"],
        "inputs_sha256": new_record["inputs_sha256"],
        "outputs_sha256": dict(sorted(new_record["outputs_sha256"].items())),
    }
    if prev_source_fp is None or prev_record is None:
        return base_entry, False, "baseline (no previous output)"
    if new_record["command_sha256"] != prev_record["command_sha256"]:
        return base_entry, False, "command or step version changed"
    if new_record["inputs_sha256"] != prev_record["inputs_sha256"]:
        return base_entry, False, "step inputs changed"
    if new_record["outputs_sha256"] != prev_record["outputs_sha256"]:
        differing = sorted(
            set(new_record["outputs_sha256"]) ^ set(prev_record["outputs_sha256"])
            | {name for name in new_record["outputs_sha256"]
               if prev_record["outputs_sha256"].get(name) != new_record["outputs_sha256"][name]})
        return base_entry, False, f"outputs differed ({', '.join(differing[:3])})"

    # Outputs, command, and inputs all matched byte-for-byte. Inherit the previous table's
    # canonical fingerprint only if the previous table entry itself was measured with the
    # exact same command, inputs, and outputs (preserving airtight transitivity across skips).
    if (prev_table_entry is not None
            and prev_table_entry.get("command_sha256") == new_record["command_sha256"]
            and prev_table_entry.get("inputs_sha256") == new_record["inputs_sha256"]
            and prev_table_entry.get("outputs_sha256") == new_record["outputs_sha256"]
            and _is_hex64(prev_table_entry.get("canonical_source_fingerprint"))):
        canonical = prev_table_entry["canonical_source_fingerprint"]
    else:
        canonical = (RETAIL_OUTPUT_UNCHANGED_FROM.get(prev_source_fp, prev_source_fp)
                     if dat_content == RETAIL_DAT_CONTENT else prev_source_fp)
    base_entry["canonical_source_fingerprint"] = canonical
    return base_entry, True, f"byte-identical -> {canonical[:12]}"
