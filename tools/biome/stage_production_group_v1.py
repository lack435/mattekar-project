"""Build and publish the canonical ADR 0030 production artifact group."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import production_v1


CANONICAL_ARTIFACT_NAMES = {
    "ACBR": "semantic_clearance_registry.bin",
    "ACBO": "dynamic_bounds.bin",
    "ACBX": "biome_exclusions.bin",
    "ACBD": "biome_dressing.bin",
}

REPORT_NAMES = (
    "source_coverage_v1.json",
    "authored_coverage_v1.json",
    "production_report_v1.json",
)
SPECIES_BINDINGS_NAME = "biome_species_bindings.json"


def _artifact_identities(directory: Path) -> dict[str, tuple[int, str]]:
    report_path = directory / "production_report_v1.json"
    try:
        report = json.loads(report_path.read_text(encoding="utf-8"))
        entries = report["artifacts"]
        species_entry = report["species_bindings"]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise production_v1.ProductionError(
            f"invalid biome production report: {exc}") from exc
    by_path = {entry.get("path"): entry for entry in entries.values()
               if isinstance(entry, dict)}
    identities: dict[str, tuple[int, str]] = {}
    for role in CANONICAL_ARTIFACT_NAMES:
        source_name = production_v1.ARTIFACT_PATHS[role]
        entry = by_path.get(source_name)
        if not isinstance(entry, dict):
            raise production_v1.ProductionError(
                f"biome production report does not describe {source_name}")
        source = directory / source_name
        payload = source.read_bytes()
        identity = hashlib.sha256(payload).hexdigest()
        if entry.get("bytes") != len(payload) or entry.get("sha256") != identity:
            raise production_v1.ProductionError(
                f"biome production report identity mismatch for {source_name}")
        identities[role] = (len(payload), identity)
    species = directory / SPECIES_BINDINGS_NAME
    species_payload = species.read_bytes()
    species_identity = hashlib.sha256(species_payload).hexdigest()
    if (not isinstance(species_entry, dict)
            or species_entry.get("path") != SPECIES_BINDINGS_NAME
            or species_entry.get("sha256") != species_identity):
        raise production_v1.ProductionError(
            "biome production report identity mismatch for biome species bindings")
    identities["species"] = (len(species_payload), species_identity)
    return identities


def _verify_published_group(
        output: Path, identities: dict[str, tuple[int, str]]) -> None:
    for role, target_name in CANONICAL_ARTIFACT_NAMES.items():
        payload = (output / target_name).read_bytes()
        if (len(payload), hashlib.sha256(payload).hexdigest()) != identities[role]:
            raise production_v1.ProductionError(
                f"published biome artifact identity mismatch for {target_name}")
    species = (output / SPECIES_BINDINGS_NAME).read_bytes()
    if (len(species), hashlib.sha256(species).hexdigest()) != identities["species"]:
        raise production_v1.ProductionError(
            "published biome artifact identity mismatch for biome species bindings")


def _publish(source: Path, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary_name = tempfile.mkstemp(
        prefix=target.name + ".", suffix=".tmp", dir=target.parent)
    try:
        with os.fdopen(handle, "wb") as stream:
            stream.write(source.read_bytes())
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary_name, target)
    except BaseException:
        try:
            os.unlink(temporary_name)
        except FileNotFoundError:
            pass
        raise


def stage_generated_group(generated: Path, output: Path) -> tuple[Path, ...]:
    """Publish a complete generated group without widening the runtime file set."""
    required = (tuple(production_v1.ARTIFACT_PATHS.values())
                 + (SPECIES_BINDINGS_NAME,) + REPORT_NAMES)
    missing = [name for name in required if not (generated / name).is_file()]
    if missing:
        raise production_v1.ProductionError(
            "generated biome group is incomplete: " + ", ".join(missing))
    identities = _artifact_identities(generated)

    published = []
    for role, target_name in CANONICAL_ARTIFACT_NAMES.items():
        source_name = production_v1.ARTIFACT_PATHS[role]
        target = output / target_name
        _publish(generated / source_name, target)
        published.append(target)
    target = output / SPECIES_BINDINGS_NAME
    _publish(generated / SPECIES_BINDINGS_NAME, target)
    published.append(target)
    # production_report_v1.json is the commit marker: consumers verify the four
    # binaries against it, so an interrupted republish is rejected as a mixed group.
    for name in REPORT_NAMES[:-1]:
        target = output / name
        _publish(generated / name, target)
        published.append(target)
    target = output / REPORT_NAMES[-1]
    _publish(generated / REPORT_NAMES[-1], target)
    published.append(target)
    _verify_published_group(output, identities)
    return tuple(published)


def build(
    source: Path,
    water: Path,
    scenery_footprints: Path,
    output: Path,
    *,
    terrain_control: Path | None = None,
) -> tuple[Path, ...]:
    if terrain_control is None:
        raise production_v1.ProductionError('biome production requires terrain control')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
            prefix="biome-production-", dir=output.parent) as temporary:
        generated = Path(temporary)
        production_v1.write_output(
            source, water, generated, scenery_footprints=scenery_footprints,
            terrain_control_path=terrain_control, provider_inputs=True,
            workers=production_v1.DEFAULT_DRESSING_WORKERS)
        return stage_generated_group(generated, output)


def _main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("water", type=Path)
    parser.add_argument("scenery_footprints", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--terrain-control", type=Path)
    args = parser.parse_args()
    try:
        published = build(
            args.source, args.water, args.scenery_footprints, args.output,
            terrain_control=args.terrain_control)
    except production_v1.ProductionError as exc:
        parser.error(str(exc))
    print(f"stage-biome-production: {len(published)} files -> {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
