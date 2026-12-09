"""Source-water components, census validation, and classification."""

from __future__ import annotations

import json
import struct
from pathlib import Path
from typing import Any, Mapping, Sequence
from tools.water import contracts_v1
from tools.water.reconstruction_common_v1 import (
    OVERRIDE_SCHEMA,
    OVERRIDE_AUTHORITY_PHRASE,
    VERTEX_SIDE,
    CELL_SIDE,
    MAX_OVERRIDE_BYTES,
    CLASS_NAMES,
    ReconstructionError,
    SourceVertex,
    SourceBlock,
    Component,
    Classification,
    _fail,
    _sha,
    _canonical,
    _round_half_away,
    _read_limited,
)


def collect_vertices(blocks: Sequence[SourceBlock]) -> dict[tuple[int, int], SourceVertex]:
    samples: dict[tuple[int, int], SourceVertex] = {}
    for block in blocks:
        for local_x in range(VERTEX_SIDE):
            for local_y in range(VERTEX_SIDE):
                key = (
                    block.block_x * CELL_SIDE + local_x,
                    block.block_y * CELL_SIDE + local_y,
                )
                value = block.vertex(local_x, local_y)
                previous = samples.setdefault(key, value)
                if previous != value:
                    _fail(f"shared source vertex {key} disagrees across landblocks")
    return samples


def build_components(samples: Mapping[tuple[int, int], SourceVertex]) -> tuple[Component, ...]:
    unseen = {key for key, value in samples.items() if value.is_water}
    components = []
    while unseen:
        seed = min(unseen)
        unseen.remove(seed)
        queue = [seed]
        members = []
        maximum_delta = 0
        while queue:
            key = queue.pop()
            members.append(key)
            height = samples[key].height_cm
            x, y = key
            for neighbor in ((x - 1, y), (x, y - 1), (x, y + 1), (x + 1, y)):
                value = samples.get(neighbor)
                if value is not None and value.is_water:
                    maximum_delta = max(
                        maximum_delta, abs(value.height_cm - height),
                    )
                    if neighbor in unseen:
                        unseen.remove(neighbor)
                        queue.append(neighbor)
        ordered = tuple(sorted(members))
        digest_input = b"".join(
            struct.pack("<iii", x, y, samples[(x, y)].height_cm)
            for x, y in ordered
        )
        components.append(Component(
            -1, ordered, seed, _sha(digest_input),
            min(x for x, _ in ordered), max(x for x, _ in ordered),
            min(y for _, y in ordered), max(y for _, y in ordered),
            min(samples[key].height_cm for key in ordered),
            max(samples[key].height_cm for key in ordered), maximum_delta,
        ))
    components.sort(key=lambda row: (-len(row.samples), row.seed))
    return tuple(Component(
        ordinal, row.samples, row.seed, row.digest,
        row.minimum_x, row.maximum_x, row.minimum_y, row.maximum_y,
        row.minimum_z_cm, row.maximum_z_cm, row.maximum_adjacent_delta_cm,
    ) for ordinal, row in enumerate(components))


def regeneration_diff(
    previous: Sequence[Component], current: Sequence[Component],
) -> dict[str, Any]:
    previous_by_digest = {row.digest: row for row in previous}
    current_by_digest = {row.digest: row for row in current}
    unchanged = sorted(set(previous_by_digest) & set(current_by_digest))
    removed = [row for row in previous if row.digest not in current_by_digest]
    added = [row for row in current if row.digest not in previous_by_digest]
    previous_sets = {row.ordinal: set(row.samples) for row in removed}
    current_sets = {row.ordinal: set(row.samples) for row in added}
    splits = []
    for row in removed:
        targets = sorted(
            ordinal for ordinal, samples in current_sets.items()
            if previous_sets[row.ordinal] & samples
        )
        if len(targets) > 1:
            splits.append({"previous": row.ordinal, "current": targets})
    merges = []
    for row in added:
        sources = sorted(
            ordinal for ordinal, samples in previous_sets.items()
            if current_sets[row.ordinal] & samples
        )
        if len(sources) > 1:
            merges.append({"previous": sources, "current": row.ordinal})
    return {
        "added_count": len(added),
        "merge_count": len(merges),
        "merges": merges,
        "removed_count": len(removed),
        "split_count": len(splits),
        "splits": splits,
        "unchanged_count": len(unchanged),
    }


def validate_component_census(
    components: Sequence[Component], inventory: Mapping[str, Any],
) -> None:
    expected = inventory["exterior"]["components"]
    if len(components) != len(expected):
        _fail("production component count differs from the P0 source census")
    for component, row in zip(components, expected):
        observed = {
            "sample_count": len(component.samples),
            "seed_x": component.seed[0],
            "seed_y": component.seed[1],
            "minimum_x": component.minimum_x,
            "maximum_x": component.maximum_x,
            "minimum_y": component.minimum_y,
            "maximum_y": component.maximum_y,
        }
        for key, value in observed.items():
            if row.get(key) != value:
                _fail(f"component {component.ordinal} {key} differs from P0 census")
        quantized_heights = {
            "minimum_elevation_millimeters": component.minimum_z_cm,
            "maximum_elevation_millimeters": component.maximum_z_cm,
            "maximum_adjacent_elevation_delta_millimeters":
                component.maximum_adjacent_delta_cm,
        }
        for key, value in quantized_heights.items():
            expected_cm = _round_half_away(row[key] / 10.0)
            tolerance = 1 if key == "maximum_adjacent_elevation_delta_millimeters" else 0
            if abs(expected_cm - value) > tolerance:
                _fail(
                    f"component {component.ordinal} {key} changes after the frozen "
                    "centimeter quantization"
                )


def classify_component(
    sample_count: int, minimum_x: int, maximum_x: int, minimum_y: int,
    maximum_y: int, minimum_z_cm: int, maximum_z_cm: int,
    maximum_adjacent_delta_cm: int,
) -> tuple[contracts_v1.BodyClass, str]:
    """Deterministic geometric classifier over one exterior type-0x10 component (ADR 0031 P5A).

    Pure and order-independent: it maps the frozen source evidence (extents in inclusive vertex
    units, elevation in centimeters) to an eligible BodyClass with a recorded reason, or to UNKNOWN
    below the sub-threshold floor. Ocean/coastal is never auto-assigned (no boundary signal in this
    corpus -- design 2); it arrives through a reviewed override. The thresholds live frozen in
    contracts_v1.P5_CLASSIFIER_THRESHOLDS and are pinned per component by the unit tests.
    """
    config = contracts_v1.P5_CLASSIFIER_THRESHOLDS
    width = maximum_x - minimum_x + 1
    height = maximum_y - minimum_y + 1
    long_side = max(width, height)
    short_side = min(width, height)
    area = width * height
    gradient = max(maximum_z_cm - minimum_z_cm, maximum_adjacent_delta_cm)

    # 1. Sub-threshold floor: a one-or-two-texel body is a single puddle sample, not a body worth a
    #    full dedicated region. Deferred to UNKNOWN and reported (nonzero source presence).
    if sample_count < config["minimum_component_samples"]:
        return contracts_v1.BodyClass.UNKNOWN, "sub-threshold extent, keep existing owner"
    # 2. River/stream: elongated AND carrying a validated elevation gradient. Flow stays zero (P4C).
    elongated = (long_side * config["river_side_ratio_denominator"] >=
                 config["river_side_ratio_numerator"] * short_side)
    if elongated and gradient >= config["river_gradient_centimeters"]:
        return (contracts_v1.BodyClass.RIVER_STREAM,
                "elongated with validated elevation gradient")
    # 3. Wetland/shallow: fragmented (low source fill) at small-to-medium extent.
    if (sample_count <= config["wetland_maximum_samples"] and
            sample_count * config["wetland_fill_denominator"] <=
            config["wetland_fill_numerator"] * area):
        return (contracts_v1.BodyClass.WETLAND_SHALLOW,
                "fragmented shallow extent, low source fill")
    # 4. Pond/pool: small and near-level.
    if (sample_count <= config["pond_maximum_samples"] and
            gradient <= config["pond_level_centimeters"]):
        return contracts_v1.BodyClass.POND_POOL, "small near-level pool"
    # 5. Lake: the default -- large/medium, bounded, not otherwise separated.
    return contracts_v1.BodyClass.LAKE, "bounded near-level body"


def _classify(component: Component) -> tuple[contracts_v1.BodyClass, str]:
    return classify_component(
        len(component.samples), component.minimum_x, component.maximum_x,
        component.minimum_y, component.maximum_y, component.minimum_z_cm,
        component.maximum_z_cm, component.maximum_adjacent_delta_cm,
    )


def load_classifications(
    components: Sequence[Component], source_identity: bytes,
    path: Path,
) -> tuple[tuple[Classification, ...], bytes]:
    """Whole-world resolver (ADR 0031 P5A). Every component is classified by the frozen geometric
    classifier; an optional reviewed override wins for the ambiguous bodies it names. Sub-threshold
    UNKNOWN components carry no Classification and default to the existing owner in build_production.
    """
    data = _read_limited(path, MAX_OVERRIDE_BYTES)
    try:
        document = json.loads(data)
    except (ValueError, TypeError) as exc:
        raise ReconstructionError(f"cannot parse classifier overrides: {exc}") from exc
    if document.get("schema") != OVERRIDE_SCHEMA:
        _fail("classifier override schema is invalid")
    if document.get("source_identity_sha256") != source_identity.hex():
        _fail("classifier overrides do not bind the accepted source corpus")
    authority = document.get("authority")
    if (not isinstance(authority, str) or
            OVERRIDE_AUTHORITY_PHRASE not in authority or
            len(authority.encode("ascii")) > 512):
        _fail("classifier override authority is absent or invalid")
    document_hash = _sha(_canonical(document))
    by_key = {(row.seed, len(row.samples)): row for row in components}
    overrides: dict[int, Classification] = {}
    seen = set()
    for row in document.get("overrides", []):
        try:
            key = ((int(row["seed_x"]), int(row["seed_y"])), int(row["sample_count"]))
            component = by_key[key]
            body_class = CLASS_NAMES[row["class"]]
            reason = str(row["reason"])
            review = str(row["review_evidence"])
        except (KeyError, TypeError, ValueError) as exc:
            raise ReconstructionError(f"invalid classifier override: {exc}") from exc
        if key in seen:
            _fail("classifier override key is duplicated")
        seen.add(key)
        if len(reason.encode("ascii")) > 512 or len(review.encode("ascii")) > 512:
            _fail("classifier override reason or review evidence is too long")
        # Overrides may only target eligible classes (the ACWR reviewed-override validator rejects a
        # deferred target); CLASS_NAMES already excludes Interior/Special/Unknown, but keep the
        # eligibility check explicit and fail-closed.
        if not contracts_v1.is_dedicated_eligible(body_class):
            _fail("classifier override targets a deferred body class")
        overrides[component.ordinal] = Classification(
            component, body_class, contracts_v1.EvidenceClass.REVIEWED_OVERRIDE,
            "override", reason, review,
            _sha(b"MattekarWaterOverrideAuthorityV1\0" + document_hash + component.digest),
            _sha(reason.encode("ascii")), _sha(review.encode("ascii")),
        )

    return classify_world(components, overrides), document_hash


def classify_world(
    components: Sequence[Component], overrides: Mapping[int, Classification] | None = None,
) -> tuple[Classification, ...]:
    """Classify the observed world geometry, with overrides only when its source was verified."""
    overrides = overrides or {}
    classifications = []
    for component in components:
        override = overrides.get(component.ordinal)
        if override is not None:
            classifications.append(override)
            continue
        body_class, reason = _classify(component)
        if body_class == contracts_v1.BodyClass.UNKNOWN:
            continue
        classifications.append(Classification(
            component, body_class, contracts_v1.EvidenceClass.GEOMETRY_AND_HEIGHT,
            "auto", reason, "",
            contracts_v1.ZERO_HASH, _sha(reason.encode("ascii")),
            contracts_v1.ZERO_HASH,
        ))
    classifications.sort(key=lambda row: row.component.ordinal)
    return tuple(classifications)
