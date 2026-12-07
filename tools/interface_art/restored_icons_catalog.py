"""ADR 0027 P3 Restored interface-art icon provider catalog (spell + item).

Emits one Restored INTERFACE_ART provider per retail icon, each as its own
single-object bundle so it satisfies the icon-owner one-object-bundle resolver
contract (BuildAcPortalIconIndex requires ObjectPaths==1, BundleObjects==1,
ExpectedClass==Texture2D, and an AC_PORTAL icon TargetKey with the matching
usage). Each provider targets the SAME AC_PORTAL icon key as the Classic provider
but at Rendition.RESTORED, so a Restored request resolves the restored texture and
a request with no restored art falls back to Classic.

Providers are Local authority (AC_PORTAL / ac.* content is Local-only) and
DERIVED_DAT provenance. datpipe generates the restored pixels locally from the
user's DATs. tools.interface_art.restore_icons_v1 remains the developer recipe
reference for parity checks against the datpipe port.

datpipe writes the runtime manifests beside runtime-restored-textures.accontent.
Paths are nominal catalog identities; the runtime loads archive variants by DID.
"""

from __future__ import annotations

import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "restored-icon-epx-scale2x-v1"
TEXTURE_CLASS = "/Script/Engine.Texture2D"

# usage -> (manifest filename, manifest schema). "spell" keeps its historical name.
USAGES = {
    "spell": ("runtime-restored-spell-icons.json",
              "mattekar.runtime-restored-spell-icons.v1"),
    "item": ("runtime-restored-item-icons.json",
             "mattekar.runtime-restored-item-icons.v1"),
}
# Back-compat: the spell manifest name and schema are still exported as
# MANIFEST_NAME / MANIFEST_SCHEMA (the historical single-usage names).
MANIFEST_NAME = USAGES["spell"][0]
MANIFEST_SCHEMA = USAGES["spell"][1]


class RestoredIconCatalogError(ValueError):
    """A restored icon manifest cannot form Restored providers."""


def _icon_key(did: int, usage: str) -> catalog.AssetKey:
    """The AC_PORTAL icon target key -- identical to the Classic provider."""
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.did32(did),
        (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, usage),),
    )


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.project_slug(slug),
    )


def _parse_did(value: str) -> int:
    text = value[2:] if value.lower().startswith("0x") else value
    try:
        did = int(text, 16)
    except ValueError as exc:
        raise RestoredIconCatalogError(f"invalid icon DID: {value!r}") from exc
    if did == 0 or (did >> 24) != 0x06:
        raise RestoredIconCatalogError(f"icon DID is not a 0x06 texture: {value!r}")
    return did


def manifest_name(usage: str) -> str:
    if usage not in USAGES:
        raise RestoredIconCatalogError(f"unknown icon usage: {usage!r}")
    return USAGES[usage][0]


def _usage_specs(manifest_root: Path, usage: str = "spell") -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """Return the Restored icon records/bundles for one usage."""
    if usage not in USAGES:
        raise RestoredIconCatalogError(f"unknown icon usage: {usage!r}")
    name, schema = USAGES[usage]
    manifest_path = manifest_root / name
    try:
        manifest = json.loads(manifest_path.read_bytes())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise RestoredIconCatalogError(
            f"restored {usage}-icon manifest is unavailable: {manifest_path}") from exc
    if (not isinstance(manifest, dict)
            or manifest.get("schema") != schema
            or not isinstance(manifest.get("icons"), dict)):
        raise RestoredIconCatalogError(
            f"restored {usage}-icon manifest schema is invalid")

    records: list[catalog.RecordSpec] = []
    bundles: list[catalog.BundleSpec] = []
    seen: set[int] = set()
    for did_key in sorted(manifest["icons"]):
        row = manifest["icons"][did_key]
        if not isinstance(row, dict):
            raise RestoredIconCatalogError(f"restored icon row is not an object: {did_key}")
        did = _parse_did(did_key)
        if did in seen:
            raise RestoredIconCatalogError(f"duplicate restored icon DID: {did_key}")
        seen.add(did)
        path = row.get("path")
        if not isinstance(path, str) or path != f"/Game/AcAssets/RuntimeRestored/{usage.title()}/{did:08X}.{did:08X}":
            raise RestoredIconCatalogError(
                f"restored icon path is invalid for {did_key}: {path!r}")
        try:
            source_hash = bytes.fromhex(row["source_sha256"])
            authoring_hash = bytes.fromhex(row["authoring_sha256"])
        except (KeyError, TypeError, ValueError) as exc:
            raise RestoredIconCatalogError(
                f"restored icon digests are invalid for {did_key}") from exc
        if len(source_hash) != 32 or len(authoring_hash) != 32:
            raise RestoredIconCatalogError(
                f"restored icon digests are not SHA-256 for {did_key}")
        recipe_revision = row.get("recipe_revision")
        if row.get("recipe_id") != RECIPE_ID or recipe_revision != 2:
            raise RestoredIconCatalogError(
                f"restored icon recipe identity is invalid for {did_key}")

        slug = f"restored-{usage}-icon-{did:08x}"
        bundle_key = _project_key(slug)
        record = catalog.RecordSpec(
            payload_key=_project_key(slug + "-payload"),
            target_key=_icon_key(did, usage),
            family=catalog.PresentationFamily.INTERFACE_ART,
            rendition=catalog.Rendition.RESTORED,
            expected_class=TEXTURE_CLASS,
            paths=(path,),
            bundle_key=bundle_key,
            source_hash=source_hash,
            authoring_hash=authoring_hash,
            recipe_id=RECIPE_ID,
            recipe_revision=recipe_revision,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract="InterfaceArtIconV1",
            provides_contract_revision=1,
        )
        records.append(record)
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.RESTORED,
            family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE_ID,
            recipe_revision=recipe_revision,
        )
        bundle.validate()
        bundles.append(bundle)

    if not records:
        raise RestoredIconCatalogError(f"restored {usage}-icon manifest has no icons")
    return tuple(records), tuple(bundles)


def family_specs(loose_root: Path):
    """Only DAT-generated icons that benefit from the recipe become Local providers.

    Base already admits AC_PORTAL/ICON/INTERFACE_ART/RESTORED as LOCAL_ONLY.
    Chrome and source art at least 256 pixels retain Classic providers.
    """
    specs = [_usage_specs(loose_root, usage) for usage in USAGES]
    return (tuple(record for records, _ in specs for record in records),
            tuple(bundle for _, bundles in specs for bundle in bundles))
