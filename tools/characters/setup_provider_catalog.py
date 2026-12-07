"""Restored CHARACTERS providers keyed by Setup (ADR 0027 Restored, ADR 0032).

Used by the Restored part family (#2722). Each manifest row
becomes one Restored CHARACTERS provider targeting the SAME AC_PORTAL Setup key as the Classic
runtime rig, in its own single-record bundle, so a Restored request resolves it and a Setup
without a row falls back to Classic. Providers are Local authority and DERIVED_DAT provenance
(generated from the player's DATs); the Base admits AC_PORTAL/SETUP/CHARACTERS/RESTORED as
LOCAL_ONLY. Paths are nominal catalog identities; the runtime loads archive records by DID.
"""

from __future__ import annotations

import dataclasses
import json

from tools.rendition import catalog_v1 as catalog


SKELETAL_MESH_CLASS = "/Script/Engine.SkeletalMesh"


class SetupProviderCatalogError(ValueError):
    """A Restored Setup manifest cannot form providers."""


@dataclasses.dataclass(frozen=True)
class SetupFamily:
    """One Restored CHARACTERS family: its manifest identity and catalog naming."""
    label: str              # error messages: "restored part"
    schema: str
    recipe_id: str
    recipe_revision: int
    rows_key: str           # manifest object holding the per-Setup rows
    usage: str              # nominal path segment under /Game/AcAssets/RuntimeRestored/
    slug_prefix: str
    contract: str


def setup_key(setup_did: int) -> catalog.AssetKey:
    """The AC_PORTAL Setup target key -- identical to the Classic runtime rig's."""
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(setup_did),
    )


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug(slug),
    )


def _parse_setup(value: str) -> int:
    try:
        did = int(value, 16)
    except (TypeError, ValueError) as exc:
        raise SetupProviderCatalogError(f"invalid Setup DID: {value!r}") from exc
    if not 0x02000000 <= did <= 0x02FFFFFF or f"0x{did:08X}" != value:
        raise SetupProviderCatalogError(f"not a canonical Setup DID: {value!r}")
    return did


def _compatibility() -> catalog.CompatibilitySpec:
    classic = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
    restored = list(classic)
    restored[int(catalog.PresentationFamily.CHARACTERS)] = catalog.Rendition.RESTORED
    return catalog.CompatibilitySpec(tuple(restored), tuple(restored))


def build_specs(family: SetupFamily, manifest_bytes: bytes) -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """One Restored CHARACTERS record and bundle per Setup row in the manifest."""
    label = family.label
    try:
        manifest = json.loads(manifest_bytes)
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise SetupProviderCatalogError(f"{label} manifest is not JSON") from exc
    if (not isinstance(manifest, dict)
            or manifest.get("schema") != family.schema
            or manifest.get("recipe_id") != family.recipe_id
            or manifest.get("recipe_revision") != family.recipe_revision
            or not isinstance(manifest.get(family.rows_key), dict)):
        raise SetupProviderCatalogError(f"{label} manifest schema or recipe is invalid")
    records: list[catalog.RecordSpec] = []
    bundles: list[catalog.BundleSpec] = []
    rows = manifest[family.rows_key]
    for did_text in sorted(rows):
        row = rows[did_text]
        did = _parse_setup(did_text)
        if not isinstance(row, dict):
            raise SetupProviderCatalogError(f"{label} row is not an object: {did_text}")
        path = f"/Game/AcAssets/RuntimeRestored/{family.usage}/{did:08X}.{did:08X}"
        if row.get("path") != path:
            raise SetupProviderCatalogError(f"{label} path is invalid for {did_text}")
        if (row.get("recipe_id") != family.recipe_id
                or row.get("recipe_revision") != family.recipe_revision):
            raise SetupProviderCatalogError(f"{label} recipe identity is invalid for {did_text}")
        try:
            source_hash = bytes.fromhex(row["source_sha256"])
            authoring_hash = bytes.fromhex(row["authoring_sha256"])
        except (KeyError, TypeError, ValueError) as exc:
            raise SetupProviderCatalogError(f"{label} digests are invalid for {did_text}") from exc
        if len(source_hash) != 32 or len(authoring_hash) != 32:
            raise SetupProviderCatalogError(f"{label} digests are not SHA-256 for {did_text}")
        slug = f"{family.slug_prefix}-{did:08x}"
        bundle_key = _project_key(slug)
        record = catalog.RecordSpec(
            payload_key=_project_key(slug + "-payload"),
            target_key=setup_key(did),
            family=catalog.PresentationFamily.CHARACTERS,
            rendition=catalog.Rendition.RESTORED,
            expected_class=SKELETAL_MESH_CLASS,
            paths=(path,),
            bundle_key=bundle_key,
            source_hash=source_hash,
            authoring_hash=authoring_hash,
            recipe_id=family.recipe_id,
            recipe_revision=family.recipe_revision,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract=family.contract,
            provides_contract_revision=1,
        )
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.RESTORED,
            family_mask=1 << int(catalog.PresentationFamily.CHARACTERS),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=family.recipe_id,
            recipe_revision=family.recipe_revision,
            compatibility=(_compatibility(),),
        )
        bundle.validate()
        records.append(record)
        bundles.append(bundle)
    if not records:
        raise SetupProviderCatalogError(f"{label} manifest has no Setups")
    return tuple(records), tuple(bundles)
