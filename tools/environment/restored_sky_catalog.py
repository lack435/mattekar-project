"""ADR 0027 Restored Environment sky: the star tile Texture2D provider (issue #1832).

datpipe ``export-runtime-restored-textures`` restores the retail star layer (GfxObj
0x010015EF over texture 0x060037DA) from the player's own DAT with the
restored-sky-stars-pinpoint-v1 recipe and lists it in runtime-restored-sky.json. That is
DAT-derived Local content (ADR 0004); the Base carries only the LOCAL_ONLY authority row.
"""

from __future__ import annotations

import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "restored-sky-stars-pinpoint-v1"
RECIPE_REVISION = 1
MANIFEST_NAME = "runtime-restored-sky.json"
MANIFEST_SCHEMA = "mattekar.runtime-restored-sky.v1"
TEXTURE_CLASS = "/Script/Engine.Texture2D"
# The fixed identity datpipe validates against the player's DAT: star GfxObj -> tile texture.
STARS = {0x010015EF: 0x060037DA}
# The UE sky parses exactly this qualifier on the star GfxObj's AC_PORTAL TEXTURE key.
USAGE_ROLE = "celestial-tex"


class RestoredSkyCatalogError(ValueError):
    """A restored sky manifest cannot form Environment providers."""


def _target_key(gfx_did: int) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.TEXTURE,
        catalog.AssetIdentity.did32(gfx_did),
        (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, USAGE_ROLE),),
    )


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.ENVIRONMENT_PROFILE,
                            catalog.AssetIdentity.project_slug(slug))


def family_specs(manifest_root: Path):
    path = manifest_root / MANIFEST_NAME
    try:
        manifest = json.loads(path.read_bytes())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise RestoredSkyCatalogError(f"restored sky manifest is unavailable: {path}") from exc
    rows = manifest.get("sky") if isinstance(manifest, dict) else None
    if (not isinstance(manifest, dict) or manifest.get("schema") != MANIFEST_SCHEMA or
            not isinstance(rows, dict)):
        raise RestoredSkyCatalogError("restored sky manifest schema is invalid")

    records = []
    bundles = []
    seen_gfx: set[int] = set()
    for gfx_key in sorted(rows):
        row = rows[gfx_key]
        try:
            gfx_did = int(gfx_key, 16)
            texture_did = int(row["texture_did"], 16)
            source_hash = bytes.fromhex(row["source_sha256"])
            authoring_hash = bytes.fromhex(row["authoring_sha256"])
        except (KeyError, TypeError, ValueError) as exc:
            raise RestoredSkyCatalogError(f"restored sky row is invalid: {gfx_key}") from exc
        if gfx_did in seen_gfx or STARS.get(gfx_did) != texture_did:
            raise RestoredSkyCatalogError(f"restored sky identity mapping is invalid: {gfx_key}")
        seen_gfx.add(gfx_did)
        object_path = row.get("path")
        if (len(source_hash) != 32 or len(authoring_hash) != 32 or
                object_path != f"/Game/AcAssets/RuntimeRestored/Sky/{gfx_did:08X}.{gfx_did:08X}"):
            raise RestoredSkyCatalogError(
                f"restored sky row violates the medium/path contract: {gfx_key}")
        if row.get("recipe_id") != RECIPE_ID or row.get("recipe_revision") != RECIPE_REVISION:
            raise RestoredSkyCatalogError(f"restored sky recipe identity is invalid: {gfx_key}")
        slug = f"restored-sky-stars-{texture_did:08x}"
        bundle_key = _project_key(slug)
        record = catalog.RecordSpec(
            payload_key=_project_key(slug + "-payload"),
            target_key=_target_key(gfx_did),
            family=catalog.PresentationFamily.ENVIRONMENT,
            rendition=catalog.Rendition.RESTORED,
            expected_class=TEXTURE_CLASS,
            paths=(object_path,),
            bundle_key=bundle_key,
            source_hash=source_hash,
            authoring_hash=authoring_hash,
            recipe_id=RECIPE_ID,
            recipe_revision=RECIPE_REVISION,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract="EnvironmentCelestialTextureV1",
            provides_contract_revision=1,
        )
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.RESTORED,
            family_mask=1 << int(catalog.PresentationFamily.ENVIRONMENT),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE_ID,
            recipe_revision=RECIPE_REVISION,
        )
        bundle.validate()
        records.append(record)
        bundles.append(bundle)
    if seen_gfx != set(STARS):
        raise RestoredSkyCatalogError("restored sky manifest does not contain the fixed star tile")
    return tuple(records), tuple(bundles)


def production_authority_targets():
    """Exact Local-authority rows the committed Base carries for the Restored star tile."""
    return tuple(
        (_target_key(gfx_did), catalog.PresentationFamily.ENVIRONMENT, catalog.Rendition.RESTORED)
        for gfx_did in sorted(STARS))
