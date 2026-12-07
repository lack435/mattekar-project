"""Restored Environment biome provider: the Local catalog records (ADR 0030, issue #1682).

The source-bound Restored provider dresses the landscape with selected small retail Setups as
Micro dressing. It is DAT-derived Local content (ADR 0033 section 3): the Local set carries the
species bindings (``payload/environment/biome/biome_species_bindings.json``, species -> retail
Setup DID, shadow and LOD policy), and the runtime bound-mesh corpus in the same set already
carries every renderable Setup, so the runtime builds each species mesh from that corpus. This
module turns the Local set's bindings into the ENVIRONMENT/RESTORED bundle the Local catalog
carries: one ``BiomeSpeciesMeshV1`` record per species, whose payload key is the retail Setup
(``ac.portal`` Setup DID32), and one ``BiomePlacementSetV1`` parent.

Provides revision 2 means "runtime Setup": the object paths are nominal ``/Game/AcAssets``
identities and no cooked package exists. The target keys are a subset of the rows the committed
Base authority admits as ``LOCAL_ONLY`` (``production_authority_targets``), so the Base does not
change. Every production species is either bound or explicitly listed in ``omitted_species``;
the latter creates no mesh record and the runtime suppresses its placements. The records never
enter the Base catalog.
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "biome-dressing-p1b-provider"
# Recipe revision 2: the species meshes come from the runtime bound-mesh corpus, not cooked
# /Game/AcAssets Setup imports.
RECIPE_REVISION = 2
# Provides revision 2 of BiomePlacementSetV1 / BiomeSpeciesMeshV1: a species payload key is the
# retail Setup the runtime builds from the Local corpus; object paths are nominal.
PROVIDES_REVISION = 2
BINDINGS_NAME = "biome_species_bindings.json"
BINDINGS_RELATIVE_PATH = Path("payload/environment/biome") / BINDINGS_NAME
PRODUCTION_SPECIES_SLUGS = (
    "desert-pebble", "dry-tuft", "glassy-shard", "hardy-shrub", "obsidian-chip",
    "reed-clump", "fern-clump", "grass-blade", "snow-grass-tip", "wet-litter",
)
_NOMINAL_ROOT = "/Game/AcAssets/RuntimeSetupMeshes/"


class BiomeProviderCatalogError(ValueError):
    """The species bindings cannot become the Restored biome bundle."""


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.ENVIRONMENT_PROFILE,
        catalog.AssetIdentity.project_slug(slug),
    )


def _setup_key(setup_did: int) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(setup_did),
    )


def _nominal_path(name: str) -> str:
    return f"{_NOMINAL_ROOT}{name}.{name}"


def _compatibility() -> catalog.CompatibilitySpec:
    classic = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
    restored = list(classic)
    restored[int(catalog.PresentationFamily.ENVIRONMENT)] = catalog.Rendition.RESTORED
    return catalog.CompatibilitySpec(tuple(restored), tuple(restored))


def production_authority_targets():
    """Exact Local-authority rows the committed Base carries for the Restored biome bundle."""
    slugs = ("biome-dressing",) + tuple(
        "biome-species-" + slug for slug in PRODUCTION_SPECIES_SLUGS)
    return tuple(
        (_project_key(slug), catalog.PresentationFamily.ENVIRONMENT,
         catalog.Rendition.RESTORED)
        for slug in slugs
    )


def _parse_setup_did(value) -> int:
    if not isinstance(value, str):
        raise BiomeProviderCatalogError("biome species Setup DID is not text")
    try:
        setup_did = int(value, 16)
    except ValueError as exc:
        raise BiomeProviderCatalogError(f"biome species Setup DID is invalid: {value}") from exc
    if not 0x02000000 <= setup_did <= 0x02FFFFFF or f"0x{setup_did:08X}" != value:
        raise BiomeProviderCatalogError(f"biome species Setup DID is not a Setup: {value}")
    return setup_did


def build_specs(binding_bytes: bytes) -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """The Restored biome bundle for one species-bindings document."""
    try:
        bindings = json.loads(binding_bytes)
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise BiomeProviderCatalogError("biome species bindings are not JSON") from exc
    if (
        not isinstance(bindings, dict)
        or bindings.get("schema") != "mattekar.biome-species-bindings.v1"
        or bindings.get("revision") != 1
        or not isinstance(bindings.get("records"), list)
    ):
        raise BiomeProviderCatalogError("biome species bindings schema is invalid")

    bundle_key = _project_key("biome-dressing-p1b")
    source_hash = hashlib.sha256(binding_bytes).digest()
    rows: list[catalog.RecordSpec] = []
    seen_species: set[str] = set()
    seen_setups: set[int] = set()
    for binding in bindings["records"]:
        if not isinstance(binding, dict):
            raise BiomeProviderCatalogError("biome species row is not an object")
        species_key = binding.get("species_key")
        if (
            not isinstance(species_key, str)
            or not species_key.startswith("species/")
            or species_key in seen_species
        ):
            raise BiomeProviderCatalogError("biome species identity is invalid or duplicated")
        setup_did = _parse_setup_did(binding.get("setup_did"))
        if setup_did in seen_setups:
            raise BiomeProviderCatalogError(f"biome species share a Setup: 0x{setup_did:08X}")
        seen_species.add(species_key)
        seen_setups.add(setup_did)
        slug = "biome-species-" + species_key.removeprefix("species/")
        rows.append(catalog.RecordSpec(
            payload_key=_setup_key(setup_did),
            target_key=_project_key(slug),
            family=catalog.PresentationFamily.ENVIRONMENT,
            rendition=catalog.Rendition.RESTORED,
            expected_class="/Script/Engine.StaticMesh",
            paths=(_nominal_path(f"Setup_{setup_did:08X}"),),
            bundle_key=bundle_key,
            source_hash=source_hash,
            authoring_hash=hashlib.sha256(
                f"{species_key}\0{setup_did:08X}".encode("ascii")).digest(),
            recipe_id=RECIPE_ID,
            recipe_revision=RECIPE_REVISION,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract="BiomeSpeciesMeshV1",
            provides_contract_revision=PROVIDES_REVISION,
        ))
    if not rows:
        raise BiomeProviderCatalogError("biome provider has no species rows")
    omitted = bindings.get("omitted_species", [])
    if (not isinstance(omitted, list)
            or any(not isinstance(key, str) for key in omitted)
            or len(omitted) != len(set(omitted)) or seen_species & set(omitted)
            or seen_species | set(omitted) != {
                "species/" + slug for slug in PRODUCTION_SPECIES_SLUGS}):
        raise BiomeProviderCatalogError(
            "biome species bindings and omissions do not close the production species set")
    rows.append(catalog.RecordSpec(
        payload_key=_project_key("p1b-biome-placement-set-payload"),
        target_key=_project_key("biome-dressing"),
        family=catalog.PresentationFamily.ENVIRONMENT,
        rendition=catalog.Rendition.RESTORED,
        expected_class="/Script/Engine.StaticMesh",
        paths=(_nominal_path("BiomePlacementSet"),),
        bundle_key=bundle_key,
        source_hash=source_hash,
        authoring_hash=hashlib.sha256(b"BiomeDressingV1\0" + binding_bytes).digest(),
        recipe_id=RECIPE_ID,
        recipe_revision=RECIPE_REVISION,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
        relation=catalog.ProvidesRelation.BUNDLE_PART,
        provides_contract="BiomePlacementSetV1",
        provides_contract_revision=PROVIDES_REVISION,
    ))
    records = tuple(rows)
    if not {row.target_key for row in records} <= {
            target for target, _family, _rendition in production_authority_targets()}:
        raise BiomeProviderCatalogError(
            "biome species bindings name a target outside the production authority set")
    members = tuple(sorted(
        (catalog.BundleMemberSpec(row.core_id()) for row in records),
        key=lambda member: member.record_core_id,
    ))
    bundle = catalog.BundleSpec(
        key=bundle_key,
        rendition=catalog.Rendition.RESTORED,
        family_mask=1 << int(catalog.PresentationFamily.ENVIRONMENT),
        members=members,
        recipe_id=RECIPE_ID,
        recipe_revision=RECIPE_REVISION,
        compatibility=(_compatibility(),),
    )
    bundle.validate()
    return records, (bundle,)


def family_specs(loose_root: Path) -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """The Restored biome bundle for the Local set assembled from ``loose_root``."""
    try:
        binding_bytes = (loose_root / BINDINGS_RELATIVE_PATH).read_bytes()
    except OSError as exc:
        raise BiomeProviderCatalogError("biome species bindings are unavailable") from exc
    return build_specs(binding_bytes)
