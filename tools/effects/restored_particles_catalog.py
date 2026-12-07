"""ADR 0027 P3-B Restored Effects particle Texture2D providers."""

from __future__ import annotations

import json
from pathlib import Path

from tools.effects.particle_identity import PARTICLES
from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "restored-effects-linear-lanczos-v1"
MANIFEST_NAME = "runtime-restored-particles.json"
MANIFEST_SCHEMA = "mattekar.runtime-restored-particles.v1"
TEXTURE_CLASS = "/Script/Engine.Texture2D"


class RestoredParticleCatalogError(ValueError):
    """A restored particle manifest cannot form Effects providers."""


def _target_key(gfx_did: int) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.TEXTURE,
        # classic_catalog derives the particle_assets.json tex record identity from
        # the nearest DID in the JSON pointer: the owning particle Gfx DID.
        catalog.AssetIdentity.did32(gfx_did),
        # Byte-identical to classic_catalog's particle_assets.json / meshes / <gfx> /
        # tex record: _slug("particle_assets-tex") -> "particle-assets-tex".
        (catalog.AssetQualifier(
            catalog.QualifierTag.USAGE_ROLE, "particle-assets-tex"),),
    )


def _project_key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.EFFECT,
                            catalog.AssetIdentity.project_slug(slug))


def family_specs(manifest_root: Path):
    path = manifest_root / MANIFEST_NAME
    try:
        manifest = json.loads(path.read_bytes())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise RestoredParticleCatalogError(
            f"restored particle manifest is unavailable: {path}") from exc
    particles = manifest.get("particles") if isinstance(manifest, dict) else None
    if (not isinstance(manifest, dict) or
            manifest.get("schema") != MANIFEST_SCHEMA or
            not isinstance(particles, dict)):
        raise RestoredParticleCatalogError("restored particle manifest schema is invalid")

    records = []
    bundles = []
    expected_textures = dict(PARTICLES)
    seen_gfx: set[int] = set()
    for gfx_key in sorted(particles):
        row = particles[gfx_key]
        try:
            gfx_did = int(gfx_key, 16)
            texture_did = int(row["texture_did"], 16)
            source_hash = bytes.fromhex(row["source_sha256"])
            authoring_hash = bytes.fromhex(row["authoring_sha256"])
        except (KeyError, TypeError, ValueError) as exc:
            raise RestoredParticleCatalogError(
                f"restored particle row is invalid: {gfx_key}") from exc
        if gfx_did in seen_gfx or expected_textures.get(gfx_did) != texture_did:
            raise RestoredParticleCatalogError(
                f"restored particle identity mapping is invalid: {gfx_key}")
        seen_gfx.add(gfx_did)
        object_path = row.get("path")
        if ((gfx_did >> 24) != 0x01 or (texture_did >> 24) != 0x06 or
                row.get("additive") is not True or len(source_hash) != 32 or
                len(authoring_hash) != 32 or not isinstance(object_path, str) or
                object_path != f"/Game/AcAssets/RuntimeRestored/Particles/{gfx_did:08X}.{gfx_did:08X}"):
            raise RestoredParticleCatalogError(
                f"restored particle row violates the medium/path contract: {gfx_key}")
        if row.get("recipe_id") != RECIPE_ID or row.get("recipe_revision") != 1:
            raise RestoredParticleCatalogError(
                f"restored particle recipe identity is invalid: {gfx_key}")
        slug = f"restored-particle-{texture_did:08x}"
        bundle_key = _project_key(slug)
        record = catalog.RecordSpec(
            payload_key=_project_key(slug + "-payload"),
            target_key=_target_key(gfx_did),
            family=catalog.PresentationFamily.EFFECTS,
            rendition=catalog.Rendition.RESTORED,
            expected_class=TEXTURE_CLASS,
            paths=(object_path,),
            bundle_key=bundle_key,
            source_hash=source_hash,
            authoring_hash=authoring_hash,
            recipe_id=RECIPE_ID,
            recipe_revision=row["recipe_revision"],
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract="EffectsParticleTextureV1",
            provides_contract_revision=1,
        )
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.RESTORED,
            family_mask=1 << int(catalog.PresentationFamily.EFFECTS),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE_ID,
            recipe_revision=row["recipe_revision"],
        )
        bundle.validate()
        records.append(record)
        bundles.append(bundle)
    if seen_gfx != set(expected_textures):
        raise RestoredParticleCatalogError(
            "restored particle manifest does not contain the fixed representative set")
    return tuple(records), tuple(bundles)


def production_authority_targets(manifest_root: Path | None = None):
    """Deterministic Base-authority rows for the fixed representative set.

    The Base fixture is source-controlled and does not depend on a Local export
    manifest. ``manifest_root`` remains accepted for caller/API
    compatibility. Local providers are read from the runtime export manifest.
    """
    del manifest_root
    return tuple(
        (_target_key(gfx_did), catalog.PresentationFamily.EFFECTS,
         catalog.Rendition.RESTORED)
        for gfx_did, _texture_did in PARTICLES)
