"""ADR 0025 P4 coverage validation for ambience and native interface audio."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import sys
from pathlib import Path


class P4CoverageError(ValueError):
    pass


_HEX_ID = re.compile(r"^0x[0-9A-F]{8}$")
_WAVE_ID = re.compile(r"^0x0A[0-9A-F]{6}$")
_SOUND_TABLE_ID = re.compile(r"^0x20[0-9A-F]{6}$")
_ELEMENT_PATH = re.compile(r"^0x[0-9A-F]{8}(?:/0x[0-9A-F]{8})*$")
_CUE = re.compile(r"^[a-z][a-z0-9_]*$")

FROZEN_P4_SHA256 = {
    "ambient_profiles.json": "616178315e4b81754a08d157ae7cbfdeb4715c0c907c036a667f93f500d23c90",
    "ambient_coverage.json": "327c04bb0dd2d09458df8ba4f32d17edf7ab2a43bec633e753c348d83ea88901",
    "interface_coverage.json": "2514ff7cb90e7ff58c8cbe82c8dcc59b4b172182b72c7054b1818a23795c5f4f",
    "audio-interface-catalog-v1.json": "a554ef2e21429230332bc78d866f4af237ebcac8fdbeca4446085a7efe6bd3b1",
}


def _parse_object(raw: bytes, path: Path) -> dict:
    def reject_constant(value: str):
        raise ValueError(f"non-finite JSON number: {value}")

    def reject_duplicate_keys(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"duplicate JSON key: {key}")
            result[key] = value
        return result

    try:
        value = json.loads(
            raw.decode("ascii"),
            parse_constant=reject_constant,
            object_pairs_hook=reject_duplicate_keys,
        )
    except (UnicodeError, ValueError) as exc:
        raise P4CoverageError(f"cannot read strict ASCII JSON {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise P4CoverageError(f"JSON root must be an object: {path}")
    return value


def _read_snapshot(path: Path) -> tuple[bytes, dict, str]:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise P4CoverageError(f"cannot read {path}: {exc}") from exc
    return raw, _parse_object(raw, path), hashlib.sha256(raw).hexdigest()


def _read_object(path: Path) -> dict:
    return _read_snapshot(path)[1]


def _require_keys(value: dict, expected: set[str], field: str):
    actual = set(value)
    if actual != expected:
        raise P4CoverageError(
            f"{field} keys disagree: missing={sorted(expected - actual)} "
            f"extra={sorted(actual - expected)}")


def _require_int(value, field: str, minimum: int = 0) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
        raise P4CoverageError(f"{field} must be an integer >= {minimum}")
    return value


def _require_number(value, field: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise P4CoverageError(f"{field} must be numeric")
    try:
        result = float(value)
    except OverflowError as exc:
        raise P4CoverageError(f"{field} is outside the finite numeric range") from exc
    if not math.isfinite(result):
        raise P4CoverageError(f"{field} must be finite")
    return result


def _require_string(value, field: str) -> str:
    if not isinstance(value, str) or not value:
        raise P4CoverageError(f"{field} must be a non-empty string")
    return value


def _validate_candidate(
        candidate, field: str, expected_index: int, expected_table_id: str | None = None) -> str:
    expected_keys = {
        "candidate_index", "sound_id", "priority", "probability", "volume",
    }
    if expected_table_id is not None:
        expected_keys.add("sound_table_id")
    if not isinstance(candidate, dict):
        raise P4CoverageError(f"{field} must be an object")
    _require_keys(candidate, expected_keys, field)
    if _require_int(candidate.get("candidate_index"), f"{field}.candidate_index") != expected_index:
        raise P4CoverageError(f"{field}.candidate_index is not contiguous")
    sound_id = candidate.get("sound_id")
    if not isinstance(sound_id, str) or not _WAVE_ID.fullmatch(sound_id):
        raise P4CoverageError(f"{field}.sound_id must be a Wave DID")
    if expected_table_id is not None and candidate.get("sound_table_id") != expected_table_id:
        raise P4CoverageError(f"{field}.sound_table_id disagrees with its catalog entry")
    priority = _require_number(candidate.get("priority"), f"{field}.priority")
    probability = _require_number(candidate.get("probability"), f"{field}.probability")
    volume = _require_number(candidate.get("volume"), f"{field}.volume")
    if not 0.0 <= priority <= 1.0 or not 0.0 <= probability <= 1.0 or volume < 0.0:
        raise P4CoverageError(f"{field} priority/probability/volume is invalid")
    return sound_id


_AMBIENT_DESCRIPTOR_KEYS = {
    "region_id", "stb_index", "stb_id", "descriptor_index", "sound_type",
    "sound_type_name", "volume", "base_chance", "min_rate", "max_rate",
    "continuous", "candidate_count", "candidates",
}

_TERRAIN_SCENE_BINDING_KEYS = {
    "terrain_type_index", "terrain_name", "scene_slot_index", "scene_type_index",
    "scene_ids", "has_ambient", "stb_index", "stb_id",
}


def _validate_ambient_descriptor(descriptor, index: int) -> tuple[tuple[int, int], str, list[str]]:
    field = f"descriptors[{index}]"
    if not isinstance(descriptor, dict):
        raise P4CoverageError(f"{field} must be an object")
    _require_keys(descriptor, _AMBIENT_DESCRIPTOR_KEYS, field)
    if descriptor.get("region_id") != "0x13000000":
        raise P4CoverageError(f"{field}.region_id is not the frozen retail region")
    stb_index = _require_int(descriptor.get("stb_index"), f"{field}.stb_index")
    descriptor_index = _require_int(
        descriptor.get("descriptor_index"), f"{field}.descriptor_index")
    stb_id = descriptor.get("stb_id")
    sound_type = descriptor.get("sound_type")
    if (not isinstance(stb_id, str) or not _SOUND_TABLE_ID.fullmatch(stb_id)
            or isinstance(sound_type, bool) or not isinstance(sound_type, int)
            or sound_type <= 0):
        raise P4CoverageError(f"{field} has invalid STB/sound-type identity")
    _require_string(descriptor.get("sound_type_name"), f"{field}.sound_type_name")
    volume = _require_number(descriptor.get("volume"), f"{field}.volume")
    base_chance = _require_number(descriptor.get("base_chance"), f"{field}.base_chance")
    min_rate = _require_number(descriptor.get("min_rate"), f"{field}.min_rate")
    max_rate = _require_number(descriptor.get("max_rate"), f"{field}.max_rate")
    is_continuous = descriptor.get("continuous")
    if (volume < 0.0 or not 0.0 <= base_chance <= 1.0 or min_rate < 0.0
            or max_rate < min_rate or not isinstance(is_continuous, bool)):
        raise P4CoverageError(f"{field} has invalid behavioral parameters")
    candidates = descriptor.get("candidates")
    if not isinstance(candidates, list) or not candidates:
        raise P4CoverageError(f"{field}.candidates must be a non-empty array")
    if _require_int(descriptor.get("candidate_count"), f"{field}.candidate_count", 1) != len(candidates):
        raise P4CoverageError(f"{field}.candidate_count disagrees")
    wave_ids = [
        _validate_candidate(candidate, f"{field}.candidates[{candidate_index}]", candidate_index)
        for candidate_index, candidate in enumerate(candidates)
    ]
    return (stb_index, descriptor_index), stb_id, wave_ids


def _validate_terrain_scene_bindings(document: dict, stb_ids: dict[int, str]) -> list[dict]:
    if (document.get("terrain_type_shift") != 2
            or document.get("terrain_type_mask") != 0x1F
            or document.get("scene_slot_shift") != 11
            or document.get("scene_slot_mask") != 0x1F):
        raise P4CoverageError("retail terrain-word ambient mapping disagrees")
    terrain_type_count = _require_int(document.get("terrain_type_count"), "terrain_type_count", 1)
    scene_type_count = _require_int(document.get("scene_type_count"), "scene_type_count", 1)
    bindings = document.get("terrain_scene_bindings")
    if not isinstance(bindings, list) or not bindings:
        raise P4CoverageError("terrain_scene_bindings must be a non-empty array")
    previous_identity = (-1, -1)
    terrain_names = {}
    slots_by_terrain = {}
    ambient_count = 0
    for index, binding in enumerate(bindings):
        field = f"terrain_scene_bindings[{index}]"
        if not isinstance(binding, dict):
            raise P4CoverageError(f"{field} must be an object")
        _require_keys(binding, _TERRAIN_SCENE_BINDING_KEYS, field)
        terrain_index = _require_int(
            binding.get("terrain_type_index"), f"{field}.terrain_type_index")
        scene_slot = _require_int(binding.get("scene_slot_index"), f"{field}.scene_slot_index")
        scene_type = _require_int(binding.get("scene_type_index"), f"{field}.scene_type_index")
        identity = (terrain_index, scene_slot)
        if (terrain_index >= terrain_type_count or scene_type >= scene_type_count
                or identity <= previous_identity):
            raise P4CoverageError(f"{field} terrain/scene identity is invalid or unordered")
        previous_identity = identity
        terrain_name = _require_string(binding.get("terrain_name"), f"{field}.terrain_name")
        if terrain_index in terrain_names and terrain_names[terrain_index] != terrain_name:
            raise P4CoverageError(f"{field} changes a terrain type name")
        terrain_names[terrain_index] = terrain_name
        slots_by_terrain.setdefault(terrain_index, []).append(scene_slot)
        scene_ids = binding.get("scene_ids")
        if (not isinstance(scene_ids, list)
                or any(not isinstance(value, str) or not _HEX_ID.fullmatch(value)
                       for value in scene_ids)):
            raise P4CoverageError(f"{field}.scene_ids is invalid")
        has_ambient = binding.get("has_ambient")
        if not isinstance(has_ambient, bool):
            raise P4CoverageError(f"{field}.has_ambient must be boolean")
        if has_ambient:
            stb_index = _require_int(binding.get("stb_index"), f"{field}.stb_index")
            if stb_ids.get(stb_index) != binding.get("stb_id"):
                raise P4CoverageError(f"{field} references an invalid ambient STB")
            ambient_count += 1
        elif binding.get("stb_index") is not None or binding.get("stb_id") is not None:
            raise P4CoverageError(f"{field} no-ambient binding must have null STB fields")
    if (set(terrain_names) != set(range(terrain_type_count))
            or any(slots != list(range(len(slots))) for slots in slots_by_terrain.values())
            or _require_int(document.get("terrain_scene_binding_count"),
                            "terrain_scene_binding_count", 1) != len(bindings)
            or _require_int(document.get("ambient_binding_count"), "ambient_binding_count")
            != ambient_count
            or _require_int(document.get("no_ambient_binding_count"), "no_ambient_binding_count")
            != len(bindings) - ambient_count):
        raise P4CoverageError("terrain/scene ambient mapping counters or ordinals disagree")
    return bindings


def validate_ambient_coverage(path: Path) -> dict:
    return _validate_ambient_coverage_document(_read_object(path))


def _validate_ambient_coverage_document(document: dict) -> dict:
    _require_keys(document, {
        "generator", "schema_version", "source_region_id", "region_count", "region_ids",
        "kind", "stb_set_count", "descriptor_count", "continuous_count",
        "intermittent_count", "candidate_reference_count", "unique_wave_count", "stb_sets",
        "terrain_type_count", "scene_type_count", "terrain_scene_binding_count",
        "ambient_binding_count", "no_ambient_binding_count", "terrain_type_shift",
        "terrain_type_mask", "scene_slot_shift", "scene_slot_mask", "terrain_scene_bindings",
        "descriptors",
    }, "ambient coverage")
    schema_version = _require_int(document.get("schema_version"), "schema_version", 1)
    region_count = _require_int(document.get("region_count"), "region_count", 1)
    if (document.get("generator") != "datpipe"
            or schema_version != 1
            or document.get("kind") != "ambient_coverage_denominator"
            or document.get("source_region_id") != "0x13000000"
            or region_count != 1
            or document.get("region_ids") != ["0x13000000"]):
        raise P4CoverageError("ambient coverage identity/schema mismatch")
    descriptors = document.get("descriptors")
    if not isinstance(descriptors, list) or not descriptors:
        raise P4CoverageError("ambient coverage descriptors must be a non-empty array")
    sets = document.get("stb_sets")
    if not isinstance(sets, list) or not sets:
        raise P4CoverageError("ambient coverage STB sets must be a non-empty array")
    stb_ids = {}
    descriptor_counts = {}
    for stb_index, stb_set in enumerate(sets):
        field = f"stb_sets[{stb_index}]"
        if not isinstance(stb_set, dict):
            raise P4CoverageError(f"{field} must be an object")
        _require_keys(stb_set, {"stb_index", "stb_id", "descriptor_count"}, field)
        stb_id = stb_set.get("stb_id")
        if (_require_int(stb_set.get("stb_index"), f"{field}.stb_index") != stb_index
                or not isinstance(stb_id, str) or not _SOUND_TABLE_ID.fullmatch(stb_id)):
            raise P4CoverageError(f"{field} identity is invalid")
        stb_ids[stb_index] = stb_id
        descriptor_counts[stb_index] = _require_int(
            stb_set.get("descriptor_count"), f"{field}.descriptor_count")
    _validate_terrain_scene_bindings(document, stb_ids)
    continuous = 0
    candidate_references = 0
    wave_ids = set()
    seen_ordinals = set()
    previous_identity = (-1, -1)
    for index, descriptor in enumerate(descriptors):
        identity, stb_id, descriptor_wave_ids = _validate_ambient_descriptor(descriptor, index)
        stb_index, descriptor_index = identity
        if (stb_ids.get(stb_index) != stb_id
                or descriptor_index >= descriptor_counts.get(stb_index, 0)
                or identity in seen_ordinals
                or identity <= previous_identity):
            raise P4CoverageError("ambient descriptor ordinal/STB identity is invalid")
        seen_ordinals.add(identity)
        previous_identity = identity
        continuous += int(descriptor["continuous"])
        candidate_references += len(descriptor_wave_ids)
        wave_ids.update(descriptor_wave_ids)
    if (_require_int(document.get("descriptor_count"), "descriptor_count", 1) != len(descriptors)
            or _require_int(document.get("continuous_count"), "continuous_count") != continuous
            or _require_int(document.get("intermittent_count"), "intermittent_count")
            != len(descriptors) - continuous
            or _require_int(document.get("stb_set_count"), "stb_set_count", 1) != len(stb_ids)
            or len(descriptors) != sum(descriptor_counts.values())
            or seen_ordinals != {
                (stb_index, descriptor_index)
                for stb_index, count in descriptor_counts.items()
                for descriptor_index in range(count)
            }
            or _require_int(document.get("candidate_reference_count"),
                            "candidate_reference_count", 1) != candidate_references
            or _require_int(document.get("unique_wave_count"), "unique_wave_count", 1)
            != len(wave_ids)):
        raise P4CoverageError("ambient coverage counters disagree")
    return document


def validate_ambient_profiles(profiles_path: Path, coverage_path: Path) -> tuple[dict, dict]:
    return _validate_ambient_profiles_documents(
        _read_object(profiles_path), _read_object(coverage_path))


def _validate_ambient_profiles_documents(profiles: dict, coverage_document: dict) -> tuple[dict, dict]:
    coverage = _validate_ambient_coverage_document(coverage_document)
    _require_keys(profiles, {
        "generator", "schema_version", "source_region_id", "region_count", "region_ids",
        "source_region_name", "stb_set_count", "descriptor_count",
        "candidate_reference_count", "unique_wave_count", "terrain_type_count",
        "scene_type_count", "terrain_scene_binding_count", "ambient_binding_count",
        "no_ambient_binding_count", "terrain_type_shift", "terrain_type_mask",
        "scene_slot_shift", "scene_slot_mask", "terrain_scene_bindings", "stb_sets",
    }, "ambient profiles")
    schema_version = _require_int(profiles.get("schema_version"), "profiles.schema_version", 1)
    profiles_region_count = _require_int(
        profiles.get("region_count"), "profiles.region_count", 1)
    if (profiles.get("generator") != "datpipe"
            or schema_version != 1
            or profiles.get("source_region_id") != coverage["source_region_id"]
            or profiles_region_count != coverage["region_count"]
            or profiles.get("region_ids") != coverage["region_ids"]
            or not isinstance(profiles.get("source_region_name"), str)
            or not profiles["source_region_name"]):
        raise P4CoverageError("ambient profiles identity/schema mismatch")
    sets = profiles.get("stb_sets")
    if not isinstance(sets, list) or not sets:
        raise P4CoverageError("ambient profiles STB sets must be a non-empty array")
    flattened = []
    for stb_index, stb_set in enumerate(sets):
        field = f"stb_sets[{stb_index}]"
        if not isinstance(stb_set, dict):
            raise P4CoverageError(f"{field} must be an object")
        _require_keys(stb_set, {"stb_index", "stb_id", "descriptor_count", "ambient_sounds"}, field)
        sounds = stb_set.get("ambient_sounds")
        if (_require_int(stb_set.get("stb_index"), f"{field}.stb_index") != stb_index
                or not isinstance(stb_set.get("stb_id"), str)
                or not _SOUND_TABLE_ID.fullmatch(stb_set["stb_id"])
                or not isinstance(sounds, list)
                or _require_int(stb_set.get("descriptor_count"),
                                f"{field}.descriptor_count") != len(sounds)):
            raise P4CoverageError(f"{field} identity/counters disagree")
        for descriptor_index, descriptor in enumerate(sounds):
            if (not isinstance(descriptor, dict)
                    or descriptor.get("stb_index") != stb_index
                    or descriptor.get("stb_id") != stb_set["stb_id"]
                    or descriptor.get("descriptor_index") != descriptor_index):
                raise P4CoverageError(f"{field} descriptor identity disagrees")
        flattened.extend(sounds)
    if (_require_int(profiles.get("stb_set_count"), "profiles.stb_set_count", 1) != len(sets)
            or _require_int(profiles.get("descriptor_count"), "profiles.descriptor_count", 1)
            != len(flattened)
            or _require_int(profiles.get("candidate_reference_count"),
                            "profiles.candidate_reference_count", 1)
            != coverage["candidate_reference_count"]
            or _require_int(profiles.get("unique_wave_count"), "profiles.unique_wave_count", 1)
            != coverage["unique_wave_count"]
            or _require_int(profiles.get("terrain_type_count"), "profiles.terrain_type_count", 1)
            != coverage["terrain_type_count"]
            or _require_int(profiles.get("scene_type_count"), "profiles.scene_type_count", 1)
            != coverage["scene_type_count"]
            or _require_int(profiles.get("terrain_scene_binding_count"),
                            "profiles.terrain_scene_binding_count", 1)
            != coverage["terrain_scene_binding_count"]
            or _require_int(profiles.get("ambient_binding_count"),
                            "profiles.ambient_binding_count") != coverage["ambient_binding_count"]
            or _require_int(profiles.get("no_ambient_binding_count"),
                            "profiles.no_ambient_binding_count")
            != coverage["no_ambient_binding_count"]
            or _require_int(profiles.get("terrain_type_shift"), "profiles.terrain_type_shift")
            != coverage["terrain_type_shift"]
            or _require_int(profiles.get("terrain_type_mask"), "profiles.terrain_type_mask")
            != coverage["terrain_type_mask"]
            or _require_int(profiles.get("scene_slot_shift"), "profiles.scene_slot_shift")
            != coverage["scene_slot_shift"]
            or _require_int(profiles.get("scene_slot_mask"), "profiles.scene_slot_mask")
            != coverage["scene_slot_mask"]
            or profiles.get("terrain_scene_bindings") != coverage["terrain_scene_bindings"]
            or flattened != coverage["descriptors"]):
        raise P4CoverageError("ambient profiles do not flatten exactly to the coverage denominator")
    return profiles, coverage


_OCCURRENCE_KEYS = {
    "layout_id", "element_path", "state_id", "media_index", "sound_type",
    "sound_type_name", "file_id", "resolution",
}


def _validate_occurrence(entry, field: str) -> tuple[int, str, str]:
    if not isinstance(entry, dict):
        raise P4CoverageError(f"{field} must be an object")
    _require_keys(entry, _OCCURRENCE_KEYS, field)
    layout_id = entry.get("layout_id")
    element_path = entry.get("element_path")
    if (not isinstance(layout_id, str) or not _HEX_ID.fullmatch(layout_id)
            or not isinstance(element_path, str) or not _ELEMENT_PATH.fullmatch(element_path)):
        raise P4CoverageError(f"{field} layout/element identity is invalid")
    _require_int(entry.get("state_id"), f"{field}.state_id")
    _require_int(entry.get("media_index"), f"{field}.media_index")
    sound_type = _require_int(entry.get("sound_type"), f"{field}.sound_type")
    _require_string(entry.get("sound_type_name"), f"{field}.sound_type_name")
    file_id = entry.get("file_id")
    if sound_type == 0:
        if entry.get("resolution") != "direct_wave" or not isinstance(file_id, str) \
                or not _WAVE_ID.fullmatch(file_id):
            raise P4CoverageError(f"{field} direct-wave resolution is invalid")
    elif entry.get("resolution") != "sound_table" or not isinstance(file_id, str) \
            or not _SOUND_TABLE_ID.fullmatch(file_id):
        raise P4CoverageError(f"{field} sound-table resolution is invalid")
    return sound_type, layout_id, file_id


def validate_interface_coverage(coverage_path: Path, catalog_path: Path) -> tuple[dict, dict]:
    return _validate_interface_coverage_documents(
        _read_object(coverage_path), _read_object(catalog_path))


def _validate_interface_coverage_documents(coverage: dict, catalog: dict) -> tuple[dict, dict]:
    _require_keys(coverage, {
        "generator", "schema_version", "kind", "status", "source",
        "media_machine_update_sound", "layout_count", "sound_media_count", "typed_media_count",
        "direct_wave_media_count", "referenced_sound_table_count", "referenced_sound_table_ids",
        "authored_media_sound_type_count", "interface_sound_type_count", "candidate_count",
        "interface_sound_types", "direct_wave_entries", "occurrences",
    }, "interface coverage")
    schema_version = _require_int(coverage.get("schema_version"), "schema_version", 1)
    if (coverage.get("generator") != "datpipe"
            or schema_version != 1
            or coverage.get("kind") != "interface_coverage_denominator"
            or coverage.get("status") != "complete"
            or coverage.get("source") != "client_local_English.dat UiLayout MediaDesc.Sound"
            or coverage.get("media_machine_update_sound") != "0x004659E0"):
        raise P4CoverageError("interface coverage identity/schema mismatch")
    _require_keys(catalog, {
        "schema", "source_sound_table_id", "bound_count", "no_counterpart_count", "bindings",
    }, "interface catalog")
    if catalog.get("schema") != "mattekar.audio-interface-catalog.v1":
        raise P4CoverageError("interface catalog schema mismatch")
    source_table_id = catalog.get("source_sound_table_id")
    if not isinstance(source_table_id, str) or not _SOUND_TABLE_ID.fullmatch(source_table_id):
        raise P4CoverageError("interface catalog source table is invalid")
    layout_count = _require_int(coverage.get("layout_count"), "layout_count", 1)
    sound_media_count = _require_int(coverage.get("sound_media_count"), "sound_media_count")
    typed_media_count = _require_int(coverage.get("typed_media_count"), "typed_media_count")
    direct_wave_media_count = _require_int(
        coverage.get("direct_wave_media_count"), "direct_wave_media_count")
    referenced_table_count = _require_int(
        coverage.get("referenced_sound_table_count"), "referenced_sound_table_count", 1)
    authored_type_count = _require_int(
        coverage.get("authored_media_sound_type_count"), "authored_media_sound_type_count", 1)
    interface_type_count = _require_int(
        coverage.get("interface_sound_type_count"), "interface_sound_type_count", 1)
    declared_candidate_count = _require_int(
        coverage.get("candidate_count"), "candidate_count", 1)
    occurrences = coverage.get("occurrences")
    direct_entries = coverage.get("direct_wave_entries")
    types = coverage.get("interface_sound_types")
    bindings = catalog.get("bindings")
    if (not isinstance(occurrences, list) or not isinstance(direct_entries, list)
            or not isinstance(types, list) or not types or not isinstance(bindings, dict)):
        raise P4CoverageError("interface coverage/catalog containers are invalid")
    occurrence_rows = [
        _validate_occurrence(entry, f"occurrences[{index}]")
        for index, entry in enumerate(occurrences)
    ]
    occurrence_order = [
        (entry["layout_id"], entry["element_path"], entry["state_id"], entry["media_index"])
        for entry in occurrences
    ]
    if occurrence_order != sorted(occurrence_order):
        raise P4CoverageError("interface occurrences are not in deterministic order")
    if len({entry[1] for entry in occurrence_rows}) > layout_count:
        raise P4CoverageError("interface occurrence layouts exceed the layout denominator")
    typed_occurrences = [
        (entry, row) for entry, row in zip(occurrences, occurrence_rows) if row[0] != 0
    ]
    direct_occurrences = [
        entry for entry, row in zip(occurrences, occurrence_rows) if row[0] == 0
    ]
    table_ids = sorted({row[2] for row in occurrence_rows if row[0] != 0})
    if (sound_media_count != len(occurrences)
            or typed_media_count != len(typed_occurrences)
            or direct_wave_media_count != len(direct_occurrences)
            or direct_entries != direct_occurrences
            or referenced_table_count != len(table_ids)
            or coverage.get("referenced_sound_table_ids") != table_ids
            or table_ids != [source_table_id]
            or authored_type_count != len({row[0] for row in occurrence_rows if row[0] != 0})):
        raise P4CoverageError("interface occurrence counters/table identities disagree")

    by_id = {}
    candidate_count = 0
    previous_sound_type = 0
    for index, entry in enumerate(types):
        field = f"interface_sound_types[{index}]"
        if not isinstance(entry, dict):
            raise P4CoverageError(f"{field} must be an object")
        _require_keys(entry, {
            "sound_type", "sound_type_name", "authored_media_occurrence_count",
            "sound_table_ids", "layout_ids", "candidate_count", "candidates",
        }, field)
        sound_type = _require_int(entry.get("sound_type"), f"{field}.sound_type", 1)
        name = _require_string(entry.get("sound_type_name"), f"{field}.sound_type_name")
        if sound_type <= previous_sound_type:
            raise P4CoverageError("interface sound types are not strictly ordered")
        previous_sound_type = sound_type
        entry_table_ids = entry.get("sound_table_ids")
        if entry_table_ids != [source_table_id]:
            raise P4CoverageError(f"{field}.sound_table_ids disagrees")
        matching = [pair for pair in typed_occurrences if pair[1][0] == sound_type]
        expected_layout_ids = sorted({pair[1][1] for pair in matching})
        if (_require_int(entry.get("authored_media_occurrence_count"),
                         f"{field}.authored_media_occurrence_count") != len(matching)
                or entry.get("layout_ids") != expected_layout_ids
                or any(pair[0]["sound_type_name"] != name for pair in matching)):
            raise P4CoverageError(f"{field} authored occurrence evidence disagrees")
        candidates = entry.get("candidates")
        if not isinstance(candidates, list) or not candidates \
                or _require_int(entry.get("candidate_count"),
                                f"{field}.candidate_count", 1) != len(candidates):
            raise P4CoverageError(f"{field}.candidates is invalid")
        for candidate_index, candidate in enumerate(candidates):
            _validate_candidate(
                candidate, f"{field}.candidates[{candidate_index}]", candidate_index,
                expected_table_id=source_table_id)
        candidate_count += len(candidates)
        by_id[sound_type] = name
    if ({row[0] for row in occurrence_rows if row[0] != 0} - set(by_id)
            or interface_type_count != len(by_id)
            or declared_candidate_count != candidate_count):
        raise P4CoverageError("interface type/candidate counters disagree")

    expected_keys = {str(sound_type) for sound_type in by_id}
    if set(bindings) != expected_keys:
        raise P4CoverageError("interface catalog must account for exactly every denominator type")
    bound_count = 0
    no_counterpart_count = 0
    for key, binding in bindings.items():
        if not isinstance(binding, dict) or binding.get("sound_type_name") != by_id[int(key)]:
            raise P4CoverageError(f"interface binding identity mismatch for {key}")
        status = binding.get("status")
        if status == "bound":
            _require_keys(binding, {"sound_type_name", "status", "cue", "owner"}, f"bindings.{key}")
            cue = binding.get("cue")
            if not isinstance(cue, str) or not _CUE.fullmatch(cue):
                raise P4CoverageError(f"bound interface type {key} has an invalid cue")
            _require_string(binding.get("owner"), f"bindings.{key}.owner")
            bound_count += 1
        elif status == "no_mattekar_counterpart":
            _require_keys(binding, {"sound_type_name", "status", "reason"}, f"bindings.{key}")
            _require_string(binding.get("reason"), f"bindings.{key}.reason")
            no_counterpart_count += 1
        else:
            raise P4CoverageError(f"interface type {key} has invalid status")
    if (_require_int(catalog.get("bound_count"), "catalog.bound_count") != bound_count
            or _require_int(catalog.get("no_counterpart_count"),
                            "catalog.no_counterpart_count") != no_counterpart_count
            or bound_count + no_counterpart_count != len(by_id)):
        raise P4CoverageError("interface catalog counters disagree")
    return coverage, catalog


def validate_frozen_p4_contract(root: Path, catalog_path: Path) -> tuple[dict, dict, dict, dict]:
    paths = {
        "ambient_profiles.json": root / "ambient_profiles.json",
        "ambient_coverage.json": root / "ambient_coverage.json",
        "interface_coverage.json": root / "interface_coverage.json",
        "audio-interface-catalog-v1.json": catalog_path,
    }
    snapshots = {name: _read_snapshot(path) for name, path in paths.items()}
    for name, expected in FROZEN_P4_SHA256.items():
        actual = snapshots[name][2]
        if actual != expected:
            raise P4CoverageError(
                f"frozen P4 contract hash mismatch for {name}: expected {expected}, got {actual}")
    profiles, ambient = _validate_ambient_profiles_documents(
        snapshots["ambient_profiles.json"][1], snapshots["ambient_coverage.json"][1])
    interface, catalog = _validate_interface_coverage_documents(
        snapshots["interface_coverage.json"][1], snapshots["audio-interface-catalog-v1.json"][1])
    if (ambient["region_count"] != 1
            or ambient["stb_set_count"] != 37
            or ambient["descriptor_count"] != 383
            or ambient["continuous_count"] != 40
            or ambient["intermittent_count"] != 343
            or ambient["candidate_reference_count"] != 383
            or ambient["unique_wave_count"] != 114
            or ambient["terrain_type_count"] != 32
            or ambient["scene_type_count"] != 89
            or ambient["terrain_scene_binding_count"] != 1024
            or ambient["ambient_binding_count"] != 1024
            or ambient["no_ambient_binding_count"] != 0
            or interface["layout_count"] != 101
            or interface["sound_media_count"] != 3
            or interface["interface_sound_type_count"] != 32
            or interface["candidate_count"] != 32
            or catalog["bound_count"] != 10
            or catalog["no_counterpart_count"] != 22):
        raise P4CoverageError("frozen P4 contract counts disagree")
    return profiles, ambient, interface, catalog


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ambient-profiles", type=Path, required=True)
    parser.add_argument("--ambient-coverage", type=Path, required=True)
    parser.add_argument("--interface-coverage", type=Path, required=True)
    parser.add_argument("--interface-catalog", type=Path, required=True)
    parser.add_argument("--require-frozen", action="store_true")
    args = parser.parse_args(argv)
    paths = {
        "ambient_profiles.json": args.ambient_profiles,
        "ambient_coverage.json": args.ambient_coverage,
        "interface_coverage.json": args.interface_coverage,
        "audio-interface-catalog-v1.json": args.interface_catalog,
    }
    snapshots = {name: _read_snapshot(path) for name, path in paths.items()}
    if args.require_frozen:
        for name, expected in FROZEN_P4_SHA256.items():
            actual = snapshots[name][2]
            if actual != expected:
                raise P4CoverageError(
                    f"frozen P4 contract hash mismatch for {name}: expected {expected}, got {actual}")
    profiles, ambient = _validate_ambient_profiles_documents(
        snapshots["ambient_profiles.json"][1], snapshots["ambient_coverage.json"][1])
    interface, catalog = _validate_interface_coverage_documents(
        snapshots["interface_coverage.json"][1], snapshots["audio-interface-catalog-v1.json"][1])
    print(
        "P4 coverage valid: "
          f"regions={ambient['region_count']} STBs={ambient['stb_set_count']} "
          f"ambient={ambient['descriptor_count']} "
          f"({ambient['continuous_count']} continuous/{ambient['intermittent_count']} intermittent) "
          f"terrain={ambient['terrain_type_count']}/{ambient['scene_type_count']} "
          f"bindings={ambient['terrain_scene_binding_count']} "
          f"interface={interface['interface_sound_type_count']} "
        f"({catalog['bound_count']} bound/{catalog['no_counterpart_count']} no counterpart) "
        f"profiles_sha256={snapshots['ambient_profiles.json'][2]}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except P4CoverageError as exc:
        print(f"P4 coverage error: {exc}", file=sys.stderr)
        raise SystemExit(2) from exc
