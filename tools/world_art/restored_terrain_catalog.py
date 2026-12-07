"""Restored World Art terrain: the Local catalog record (ADR 0027 P3-A, issue #1682).

The Restored terrain array is DAT-derived Local content generated on the player's machine:
datpipe ``export-runtime-terrain-array-restored`` restores every retail terrain type (the
tileable Lanczos recipe, tools/world_art/restore_terrain_v1.py is its reference) into the loose
artifact runtime-terrain-array-restored.acta, and UAcAssetLibrary builds the Texture2DArray from
it at run time. Terrain rendering does not resolve through the catalog, so this record's
load-bearing job is to set the WORLD_ART Restored bit in the accepted Local pack's family mask --
the gate the coordinator uses to elevate World Art to Restored. It never enters the Base
catalog (ADR 0004); Base carries only the LOCAL_ONLY authority row below.

The provider targets the SAME MATTEKAR terrain-array key as the Classic provider
(classic_catalog emits the terrain_splat.json 'array' leaf as
_project_key(TEXTURE, "terrain_splat-array")), at Rendition.RESTORED, so it is the Restored
variant of that target and the committed Base authority's exact LOCAL_ONLY override admits it.
The object path is a nominal /Game/AcAssets identity (like the other Local families): the
runtime reads the loose artifact, not a cooked package.
"""

from __future__ import annotations

import hashlib

from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "restored-terrain-lanczos-v1"
# Recipe revision 2: the same resample and unsharp as revision 1 (the reviewed Pillow masters),
# now built by datpipe at 1024 px and stored as BC1 with precomputed mips.
RECIPE_REVISION = 2
ARTIFACT_NAME = "runtime-terrain-array-restored.acta"
TEXTURE_ARRAY_CLASS = "/Script/Engine.Texture2DArray"
OBJECT_PATH = "/Game/AcAssets/World/Terrain/T_AcTerrainArrayRestored.T_AcTerrainArrayRestored"
# The Classic terrain-array target key's project slug. classic_catalog emits the
# terrain_splat.json 'array' leaf as _project_key(TEXTURE, "terrain_splat-array"),
# whose _slug() lowercases and maps the underscore to a dash. The Restored provider
# must target this byte-identically so the Base LOCAL_ONLY row applies to it.
_TERRAIN_ARRAY_SLUG = "terrain-splat-array"


def _terrain_array_key() -> catalog.AssetKey:
    """The MATTEKAR terrain-array target key -- identical to the Classic provider."""
    return _project_key(_TERRAIN_ARRAY_SLUG)


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.TEXTURE,
        catalog.AssetIdentity.project_slug(slug),
    )


def _compatibility() -> catalog.CompatibilitySpec:
    classic = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
    restored = list(classic)
    restored[int(catalog.PresentationFamily.WORLD_ART)] = catalog.Rendition.RESTORED
    return catalog.CompatibilitySpec(tuple(restored), tuple(restored))


def family_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """The one WORLD_ART/RESTORED record and bundle the Local catalog carries."""
    bundle_key = _project_key("restored-terrain-splat-array")
    record = catalog.RecordSpec(
        payload_key=_project_key("restored-terrain-splat-array-payload"),
        target_key=_terrain_array_key(),
        family=catalog.PresentationFamily.WORLD_ART,
        rendition=catalog.Rendition.RESTORED,
        expected_class=TEXTURE_ARRAY_CLASS,
        paths=(OBJECT_PATH,),
        bundle_key=bundle_key,
        source_hash=hashlib.sha256(ARTIFACT_NAME.encode("ascii")).digest(),
        authoring_hash=hashlib.sha256(
            f"{RECIPE_ID}\0{RECIPE_REVISION}\0{OBJECT_PATH}".encode("ascii")).digest(),
        recipe_id=RECIPE_ID,
        recipe_revision=RECIPE_REVISION,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
        relation=catalog.ProvidesRelation.BUNDLE_PART,
        provides_contract="WorldArtTerrainArrayV1",
        provides_contract_revision=1,
    )
    bundle = catalog.BundleSpec(
        key=bundle_key,
        rendition=catalog.Rendition.RESTORED,
        family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=RECIPE_ID,
        recipe_revision=RECIPE_REVISION,
        compatibility=(_compatibility(),),
    )
    bundle.validate()
    return (record,), (bundle,)


def production_authority_targets():
    """Exact Local-authority row for the Restored terrain provider: the committed Base
    authorizes Local for the terrain-array target at WORLD_ART/RESTORED."""
    return ((_terrain_array_key(), catalog.PresentationFamily.WORLD_ART,
             catalog.Rendition.RESTORED),)
