"""Measure the current ADR 0028 legacy-manifest corpus deterministically.

The report is technical evidence, not ADR 0027's product-family denominator.
It inventories parser pressure, key shapes, runtime owners, and logical payload
rows without editing or deriving the player-facing family fixtures owned by
ADR 0027.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Iterator


REPORT_SCHEMA = "mattekar.rendition-technical-inventory.v1"
OBJECT_PATH_PREFIXES = ("/Game/", "/AcBridge/")
HEX_KEY = re.compile(r"0x[0-9A-Fa-f]{4,8}(?:_p[0-9]+)?\Z")


# Historical owner of each legacy manifest in the ADR 0028 corpus on disk. This is a
# corpus inventory, not a live runtime-ownership claim: several of these payloads
# (setup_skeletal.json, setup_meshes.json, gfx_meshes.json, setup_overrides.json,
# setup_surface_slots.json, ...) are no longer loaded by the runtime at all, which
# serves them from the cookless runtime corpora instead. The table stays as-is so the
# sha-pinned technical inventory report keeps measuring the same corpus; do not
# "correct" it to follow runtime retirements.
RUNTIME_OWNERS = {
    "ambient_profiles.json": ("UAcAudioDomain",),
    "cursor_assets.json": ("UMattekarCursorSubsystem",),
    "envcell_meshes.json": ("UAcAssetLibrary",),
    "envcell_shapes.json": ("UAcAssetLibrary",),
    "gfx_meshes.json": ("UAcAssetLibrary",),
    "item_icon_assets.json": ("UAcInventoryDomain",),
    "landblock_coverage.json": ("UAcWorldStreamer",),
    "landblock_envcells.json": ("UAcWorldStreamer",),
    "landblock_meshes.json": ("UAcAssetLibrary",),
    "override_assets.json": ("UAcAssetLibrary",),
    "palette_assets.json": ("UAcAssetLibrary",),
    "particle_assets.json": ("UAcAssetLibrary",),
    "portalspace_assets.json": ("UAcAssetLibrary", "UAcTeleportGate"),
    "preworld_art.json": ("UAcPreWorldArt",),
    "script_particles.json": ("UAcAssetLibrary",),
    "setup_lights.json": ("UAcAssetLibrary",),
    "setup_meshes.json": ("UAcAssetLibrary",),
    "setup_overrides.json": ("UAcAssetLibrary",),
    "setup_particles.json": ("UAcAssetLibrary",),
    "setup_parts.json": ("UAcAssetLibrary",),
    "setup_placements.json": ("UAcAssetLibrary",),
    "setup_skeletal.json": ("UAcAssetLibrary",),
    "setup_surface_slots.json": ("UAcAssetLibrary",),
    "sound_assets.json": ("UAcSoundRegistry",),
    "spell_icon_assets.json": ("UAcActionBarDomain",),
    "surface_assets.json": ("UAcAssetLibrary",),
    "surface_response.json": ("UAcAssetLibrary",),
    "terrain_splat.json": ("UAcAssetLibrary",),
    "terrain_world.json": ("UAcWorldStreamer",),
    "weather_profiles.json": ("UAcAssetLibrary",),
}


class InventoryError(RuntimeError):
    """The measured corpus is unreadable or violates its current contract."""


def _reject_constant(value: str) -> None:
    raise InventoryError(f"non-finite JSON number {value}")


def _unique_object(pairs: list[tuple[str, object]]) -> dict[str, object]:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise InventoryError(f"duplicate JSON member {key!r}")
        result[key] = value
    return result


def _load_json(path: Path) -> object:
    try:
        text = path.read_text(encoding="utf-8")
        return json.loads(
            text,
            object_pairs_hook=_unique_object,
            parse_constant=_reject_constant,
        )
    except (OSError, UnicodeError, ValueError) as exc:
        raise InventoryError(f"cannot inventory {path}: {exc}") from exc


@dataclass
class JsonMetrics:
    object_count: int = 0
    object_members: int = 0
    array_count: int = 0
    array_elements: int = 0
    scalar_count: int = 0
    max_depth: int = 0
    max_object_members: int = 0
    max_array_elements: int = 0
    max_string_bytes: int = 0
    object_path_count: int = 0
    max_object_path_bytes: int = 0
    hex_member_count: int = 0

    def as_dict(self) -> dict[str, int]:
        return dict(sorted(vars(self).items()))


def _measure(value: object) -> JsonMetrics:
    metrics = JsonMetrics()
    stack: list[tuple[object, int]] = [(value, 1)]
    while stack:
        current, depth = stack.pop()
        metrics.max_depth = max(metrics.max_depth, depth)
        if isinstance(current, dict):
            metrics.object_count += 1
            metrics.object_members += len(current)
            metrics.max_object_members = max(metrics.max_object_members, len(current))
            for key, child in current.items():
                key_bytes = len(key.encode("utf-8"))
                metrics.max_string_bytes = max(metrics.max_string_bytes, key_bytes)
                if HEX_KEY.fullmatch(key):
                    metrics.hex_member_count += 1
                stack.append((child, depth + 1))
        elif isinstance(current, list):
            metrics.array_count += 1
            metrics.array_elements += len(current)
            metrics.max_array_elements = max(metrics.max_array_elements, len(current))
            stack.extend((child, depth + 1) for child in current)
        else:
            metrics.scalar_count += 1
            if isinstance(current, str):
                encoded = current.encode("utf-8")
                metrics.max_string_bytes = max(metrics.max_string_bytes, len(encoded))
                if current.startswith(OBJECT_PATH_PREFIXES):
                    metrics.object_path_count += 1
                    metrics.max_object_path_bytes = max(
                        metrics.max_object_path_bytes, len(encoded)
                    )
    return metrics


def _logical_payload_rows(name: str, value: object, metrics: JsonMetrics) -> int:
    """Count asset rows after applying current compact-manifest expansion.

    Most manifests carry literal object paths, so their row count is the path
    count. setup_skeletal.json is the exception: suffix mode reconstructs one
    mesh and every animation path from compact values at runtime.
    """
    if name != "setup_skeletal.json" or not isinstance(value, dict):
        return metrics.object_path_count
    assets = value.get("assets")
    if not isinstance(assets, dict):
        raise InventoryError("setup_skeletal.json has no assets object")
    count = 0
    for setup_id, row in assets.items():
        if not HEX_KEY.fullmatch(setup_id) or not isinstance(row, dict):
            raise InventoryError("setup_skeletal.json contains an invalid setup row")
        if "mesh" in row:
            count += 1
        for field in ("anims", "raw_anims", "transitions"):
            entries = row.get(field, {})
            if not isinstance(entries, dict):
                raise InventoryError(f"setup_skeletal {field} is not an object")
            count += len(entries)
        if "default" in row:
            count += 1
    return count


def _classification(name: str, metrics: JsonMetrics) -> str:
    if name.endswith(".hashes.json") or name == "pass.hashes.json":
        return "producer-checkpoint"
    if "coverage" in name:
        return "coverage-evidence"
    if metrics.object_path_count > 0 or name == "setup_skeletal.json":
        return "payload-catalog-input"
    if name in RUNTIME_OWNERS:
        return "runtime-semantic-input"
    return "producer-input-or-evidence"


def _iter_json(root: Path) -> Iterator[Path]:
    yield from sorted(path for path in root.rglob("*.json") if path.is_file())


def build_inventory_roots(roots: list[tuple[str, Path]]) -> dict[str, object]:
    if not roots:
        raise InventoryError("at least one inventory root is required")
    for label, root in roots:
        if not re.fullmatch(r"[a-z][a-z0-9-]{0,31}", label):
            raise InventoryError(f"invalid inventory-root label: {label!r}")
        if not root.is_dir():
            raise InventoryError(f"inventory root does not exist: {root}")
    if len({label for label, _ in roots}) != len(roots):
        raise InventoryError("duplicate inventory-root label")
    rows: list[dict[str, object]] = []
    corpus_hash = hashlib.sha256()
    totals = JsonMetrics()
    total_bytes = 0
    total_payload_rows = 0
    for root_label, content_root in sorted(roots):
      for path in _iter_json(content_root):
        relative = root_label + "/" + path.relative_to(content_root).as_posix()
        raw = path.read_bytes()
        digest = hashlib.sha256(raw).hexdigest()
        value = _load_json(path)
        metrics = _measure(value)
        logical_rows = _logical_payload_rows(path.name, value, metrics)
        total_bytes += len(raw)
        total_payload_rows += logical_rows
        for field in vars(totals):
            if field.startswith("max_"):
                setattr(totals, field, max(getattr(totals, field), getattr(metrics, field)))
            else:
                setattr(totals, field, getattr(totals, field) + getattr(metrics, field))
        corpus_hash.update(len(relative.encode("utf-8")).to_bytes(4, "little"))
        corpus_hash.update(relative.encode("utf-8"))
        corpus_hash.update(bytes.fromhex(digest))
        rows.append({
            "bytes": len(raw),
            "classification": _classification(path.name, metrics),
            "logical_payload_rows": logical_rows,
            "metrics": metrics.as_dict(),
            "path": relative,
            "runtime_owners": list(RUNTIME_OWNERS.get(path.name, ())),
            "sha256": digest,
        })
    if not rows:
        raise InventoryError("no JSON manifests under the inventory roots")
    return {
        "schema": REPORT_SCHEMA,
        "source_corpus_id": corpus_hash.hexdigest(),
        "summary": {
            "file_count": len(rows),
            "logical_payload_rows": total_payload_rows,
            "metrics": totals.as_dict(),
            "total_bytes": total_bytes,
        },
        "files": rows,
    }


def build_inventory(content_root: Path) -> dict[str, object]:
    """Compatibility wrapper for tests and single-root callers."""
    return build_inventory_roots([("runtime", content_root)])


def canonical_report_bytes(report: dict[str, object]) -> bytes:
    return (json.dumps(
        report, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
    ) + "\n").encode("ascii")


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("content_root", type=Path)
    parser.add_argument("--authoring-root", type=Path)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    roots = [("runtime", args.content_root.resolve())]
    if args.authoring_root is not None:
        roots.append(("authoring", args.authoring_root.resolve()))
    report = build_inventory_roots(roots)
    encoded = canonical_report_bytes(report)
    if args.out is None:
        print(encoded.decode("ascii"), end="")
    else:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(encoded)
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
