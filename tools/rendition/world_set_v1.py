"""Manifest for one independently published world presentation set."""

from __future__ import annotations

import base64
import hashlib
from dataclasses import dataclass
from pathlib import Path

from tools.rendition import biome_coverage_tier_v1 as coverage
from tools.rendition import biome_family_dressing_tier_v1 as family_dressing
from tools.rendition import biome_ground_fields_tier_v1 as ground_fields
from tools.rendition import biome_town_wear_tier_v1 as town_wear
from tools.rendition import meshrep_cache_v1 as meshrep_cache
from tools.rendition import strict_json
from tools.rendition.dat_source_v1 import require_source_identity


SCHEMA = "mattekar.world-set.v1"
MANIFEST_NAME = "world-set.json"
RUNTIME_ABI = 1
MAX_MANIFEST_BYTES = 64 * 1024 * 1024
REQUIRED_TIERS = (coverage, family_dressing, ground_fields, town_wear)
TIERS = (*REQUIRED_TIERS, meshrep_cache)
_FIELDS = {"schema", "source_identity", "bake_inputs_sha256", "runtime_min", "runtime_max", "tiers", "set_id"}
# A set baked from a server's patches over clean DATs names those DATs and the land records it was baked from,
# so a landblock keeps its cover while its records stay the same (#10013). Installed Setups and games ignore it.
_OVERLAY_FIELDS = {"base_source_identity", "land_records"}
# A set with a MeshRepCache names the prop exports it was made from (world_set_props_v1). Ignored by games and Setups.
_PROPS_FIELDS = {"corpora"}


def _canonical(value):
    return strict_json.canonical_bytes(value, max_bytes=MAX_MANIFEST_BYTES, label="world set")


def _set_id(value):
    return hashlib.sha256(_canonical({key: item for key, item in value.items()
                                     if key != "set_id"})).hexdigest()


@dataclass(frozen=True)
class WorldSet:
    value: dict
    indexes: tuple

    @property
    def set_id(self) -> str:
        return self.value["set_id"]

    def canonical_json(self) -> bytes:
        return _canonical(self.value)

    def files(self):
        for tier, index in self.indexes:
            for entry in index.entries:
                yield f"{tier.DIRECTORY_NAME}/{entry.relative_name}", entry

    def validate_directory(self, directory: Path) -> None:
        for tier, index in self.indexes:
            tier.validate_directory(directory / tier.DIRECTORY_NAME, index)

    def matches(self, source_identity: str, runtime_abi: int = RUNTIME_ABI) -> bool:
        return (source_identity == self.value["source_identity"]
                and self.value["runtime_min"] <= runtime_abi <= self.value["runtime_max"])


def parse(data: bytes) -> WorldSet:
    value = strict_json.loads(data, max_bytes=MAX_MANIFEST_BYTES)
    strict_json.require_members(value, _FIELDS | ({"overlay", "props"} & value.keys()), "world-set manifest")
    if value["schema"] != SCHEMA:
        raise ValueError("world-set schema is unsupported")
    require_source_identity(value["source_identity"])
    strict_json.hex32(value["bake_inputs_sha256"], "world set bake inputs")
    strict_json.hex32(value["set_id"], "world set identity")
    minimum = strict_json.uint(value["runtime_min"], "world-set minimum runtime ABI")
    maximum = strict_json.uint(value["runtime_max"], "world-set maximum runtime ABI")
    if not 1 <= minimum <= maximum:
        raise ValueError("world-set runtime range is invalid")
    if "overlay" in value:
        strict_json.require_members(value["overlay"], _OVERLAY_FIELDS, "world-set overlay")
        require_source_identity(value["overlay"]["base_source_identity"])
        base64.b64decode(value["overlay"]["land_records"], validate=True)
    if "props" in value:
        strict_json.require_members(value["props"], _PROPS_FIELDS, "world-set props")
        if not isinstance(value["props"]["corpora"], dict):
            raise ValueError("world-set props are malformed")
        for digest in value["props"]["corpora"].values():
            strict_json.hex32(digest, "world-set prop export")
    tiers = value["tiers"]
    required = {tier.DIRECTORY_NAME for tier in REQUIRED_TIERS}
    allowed = {tier.DIRECTORY_NAME for tier in TIERS}
    if not isinstance(tiers, dict) or not required <= tiers.keys() <= allowed:
        raise ValueError("world set must list all four biome tiers and at most one mesh cache")
    indexes = tuple((tier, tier.parse(_canonical(tiers[tier.DIRECTORY_NAME])))
                    for tier in TIERS if tier.DIRECTORY_NAME in tiers)
    if value["set_id"] != _set_id(value):
        raise ValueError("world set identity does not bind the manifest")
    return WorldSet(value, indexes)


def overlay_section(base_source_identity: str, land_records: bytes) -> dict:
    return {"base_source_identity": base_source_identity,
            "land_records": base64.b64encode(land_records).decode("ascii")}


def assemble(directory: Path, source_identity: str, bake_inputs_sha256: str, overlay: dict | None = None,
             props: dict | None = None) -> WorldSet:
    """Collect previously baked tiers and validate their complete file indexes."""
    tiers = {tier.DIRECTORY_NAME: tier.build_index(directory / tier.DIRECTORY_NAME).value
             for tier in REQUIRED_TIERS}
    cache_directory = directory / meshrep_cache.DIRECTORY_NAME
    if cache_directory.exists():
        tiers[meshrep_cache.DIRECTORY_NAME] = meshrep_cache.build_index(cache_directory).value
    value = {"schema": SCHEMA, "source_identity": source_identity,
             "bake_inputs_sha256": bake_inputs_sha256,
             "runtime_min": RUNTIME_ABI, "runtime_max": RUNTIME_ABI, "tiers": tiers}
    if overlay is not None:
        value["overlay"] = overlay
    if props is not None:
        value["props"] = props
    value["set_id"] = _set_id(value)
    return parse(_canonical(value))
