"""Generate the source-controlled ADR 0028 P2 Base-only proof sidecars."""

from __future__ import annotations

import argparse
import hashlib
import shutil
import tempfile
from pathlib import Path

from tools.rendition import artifact_v1 as artifact
from tools.rendition import authority_v1 as authority
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import catalog_v1 as catalog
from tools.rendition import catalog_v2
from tools.rendition import envelope_v2 as envelope
from tools.rendition import representation_plan_v1 as representation
from tools.biome import p2_catalog as biome_p2_catalog
from tools.biome import provider_catalog_v1 as biome_provider_catalog
from tools.water import p2_catalog as water_p2_catalog
from tools.world_art import restored_terrain_catalog, temperate_tree_catalog, volcanic_pillar_catalog, volcanic_deadwood_catalog
from tools.world_art import desert_cactus_catalog, desert_shrub_catalog, desert_sandstone_catalog, beach_palm_catalog, short_palm_catalog
from tools.world_art import cave_boulder_catalog, ancient_menhir_catalog, cloud_scenery_catalog, corner_palm_catalog, sho_screen_catalog
from tools.world_art import volcanic_vent_catalog, volcanic_conifer_catalog, cobalt_crystal_catalog
from tools.world_art import ancient_head_catalog, sanctuary_tablet_catalog
from tools.world_art import sho_table_catalog, sho_urn_catalog, sho_scroll_catalog
from tools.world_art import academy_banner_catalog, academy_rug_catalog
from tools.world_art import academy_world_map_catalog
from tools.world_art import academy_wide_map_catalog
from tools.world_art import wai_jhou_sign_catalog
from tools.world_art import amber_geyser_catalog
from tools.effects import restored_particles_catalog
from tools.effects import remastered_portal_space_catalog
from tools.environment import restored_sky_catalog
from tools.interface_art import remastered_drop_marks, remastered_item_icons


PACK_ID = "mattekar-p2-base"
OBJECT_PATH = "/Game/Mattekar/Rendition/BaseProof/T_P2BaseMap.T_P2BaseMap"
PROOF_POINTER = "mattekar/p2-base-proof"

# The checked-in production Base source that production_pack_v1.py republishes verbatim. Its Classic
# representation policy is the same permanent runtime floor used by editor and player; authorized
# higher-rendition providers retain precedence through catalog resolution.
_PRODUCTION_BASE_SOURCE = (
    Path(__file__).resolve().parents[2] / "ue" / "Content" / "Mattekar" / "Rendition" / "Base")
_AUTHORED_RUNTIME_SOURCE = _PRODUCTION_BASE_SOURCE.parent / "Authored"

# Project-authored runtime metadata consumed directly by the shipping runtime. These names are
# deliberately explicit: DAT-derived Classic manifests are Local install products and must never
# leak back into the authored payload.
AUTHORED_RUNTIME_SIDECARS = (
    "terrain_splat.json",
    "override_assets.json",
    "surface_assets.json",
    "surface_shader_variants.json",
    "portalspace_assets.json",
)


class BuildP2BaseError(RuntimeError):
    """The authored Base inputs cannot produce a complete runtime identity."""


def _slot(name: str, data: bytes) -> artifact.ArtifactEntry:
    return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())


def _runtime_classic_scopes() -> tuple:
    """Admit every supported DAT-derived Classic namespace to its runtime archive.

    This policy is identical in editor and player. Authored higher-rendition providers still win through
    catalog resolution; the runtime route is the permanent Classic floor when no authorized provider exists.

    WORLD_ART was left representative-only under A2b-2a (the CHARACTERS scope alone); a live look proved
    every non-representative static mirrored object (weapons, kegs, props, dropped items) then resolved
    COOKED_ONLY and rendered as a placeholder cube in the zero-cook world. This adds the matching
    WORLD_ART scope so those objects take their runtime bound-mesh instead.
    """
    # ADR 0033 zero-cook audio: the same argument extends to the AUDIO_SOURCES family. Without a scope
    # the sound representation policy defaults CookedOnly for every wave except the single reviewed
    # representative (0x0A000002, the exact row below), so in a cookless build the other ~785 registry
    # waves resolve to a cooked SoundWave uasset that does not exist, the audio registry never becomes
    # resident, and audio ownership never engages. The runtime archive carries all 786 waves (retail
    # Classic source PCM), so admit the whole AC-Portal WAVE namespace to the runtime route here.
    #
    # Canonical scope order is sort_key = (namespace, has-semantic-kind, semantic-kind, family,
    # rendition): SETUP (kind 0, WORLD_ART then CHARACTERS), GFX_OBJ (kind 1, WORLD_ART), then
    # WAVE (kind 6, AUDIO_SOURCES).
    return (
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL,
            catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.CLASSIC,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            catalog.AssetKind.SETUP,
        ),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL,
            catalog.PresentationFamily.CHARACTERS,
            catalog.Rendition.CLASSIC,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            catalog.AssetKind.SETUP,
        ),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL,
            catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.CLASSIC,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            catalog.AssetKind.GFX_OBJ,
        ),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL,
            catalog.PresentationFamily.AUDIO_SOURCES,
            catalog.Rendition.CLASSIC,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            catalog.AssetKind.WAVE,
        ),
    )


def runtime_representation_policy_bytes() -> bytes:
    """Permanent Classic policy for editor and player: all supported DAT namespaces use runtime."""
    representative_setup = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(0x02000001))
    representative_wave = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL, catalog.AssetKind.WAVE,
        catalog.AssetIdentity.did32(0x0A000002))
    return representation.RepresentationPolicyV1(
        representation.CONTENT_CONTRACT_REVISION,
        scopes=_runtime_classic_scopes(),
        exact=(
            representation.RepresentationPolicyExact(
                representative_setup, catalog.PresentationFamily.WORLD_ART,
                catalog.Rendition.CLASSIC,
                representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),
            representation.RepresentationPolicyExact(
                representative_setup, catalog.PresentationFamily.CHARACTERS,
                catalog.Rendition.CLASSIC,
                representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),
            representation.RepresentationPolicyExact(
                representative_wave, catalog.PresentationFamily.AUDIO_SOURCES,
                catalog.Rendition.CLASSIC,
                representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),
        ),
    ).canonical_json()


def write_runtime_representation_policy(output: Path) -> Path:
    """Update only the Classic representation policy, preserving the shipped authored catalog."""
    output.mkdir(parents=True, exist_ok=True)
    path = output / representation.SIDECAR_NAME
    path.write_bytes(runtime_representation_policy_bytes())
    return path


def _content(authored_runtime_source: Path) -> tuple:
    """The Base's catalog rows and its authority policy, both built from the same record specs.

    Returns (records, bundles, preimages, authority policy bytes); build() turns the rows into the
    catalog, which costs far more than the specs and the policy do.
    """
    pointer_hash = hashlib.sha256(PROOF_POINTER.encode("ascii")).hexdigest()
    target_key, preimage = catalog.composite_key(
        catalog.AssetKind.UI_ART,
        "preworld-art",
        1,
        (),
        (("pointer", pointer_hash),),
    )
    bundle_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("p2-base-map-bundle"),
    )
    record = catalog.RecordSpec(
        payload_key=target_key,
        target_key=target_key,
        family=catalog.PresentationFamily.INTERFACE_ART,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.Texture2D",
        paths=(OBJECT_PATH,),
        bundle_key=bundle_key,
        source_hash=hashlib.sha256(b"mattekar-p2-base-checker-source-v1").digest(),
        authoring_hash=hashlib.sha256(OBJECT_PATH.encode("ascii")).digest(),
        recipe_id="p2-base-proof",
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
        license_id="MIT",
    )
    bundle = catalog.BundleSpec(
        key=bundle_key,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id="p2-base-proof",
        recipe_revision=1,
    )
    biome_records, biome_bundles = biome_p2_catalog.build_specs()
    water_records, water_bundles = water_p2_catalog.build_specs()
    portal_records, portal_bundles = remastered_portal_space_catalog.build_specs(
        authored_runtime_source)
    tree_records, tree_bundles = temperate_tree_catalog.build_specs()
    pillar_records, pillar_bundles = volcanic_pillar_catalog.build_specs()
    deadwood_records, deadwood_bundles = volcanic_deadwood_catalog.build_specs()
    cactus_records, cactus_bundles = desert_cactus_catalog.build_specs()
    shrub_records, shrub_bundles = desert_shrub_catalog.build_specs()
    sandstone_records, sandstone_bundles = desert_sandstone_catalog.build_specs()
    palm_records, palm_bundles = beach_palm_catalog.build_specs()
    short_palm_records, short_palm_bundles = short_palm_catalog.build_specs()
    corner_palm_records, corner_palm_bundles = corner_palm_catalog.build_specs()
    screen_records, screen_bundles = sho_screen_catalog.build_specs()
    table_records, table_bundles = sho_table_catalog.build_specs()
    urn_records, urn_bundles = sho_urn_catalog.build_specs()
    scroll_records, scroll_bundles = sho_scroll_catalog.build_specs()
    banner_records, banner_bundles = academy_banner_catalog.build_specs()
    rug_records, rug_bundles = academy_rug_catalog.build_specs()
    map_records, map_bundles = academy_world_map_catalog.build_specs()
    wide_map_records, wide_map_bundles = academy_wide_map_catalog.build_specs()
    sign_records, sign_bundles = wai_jhou_sign_catalog.build_specs()
    geyser_records, geyser_bundles = amber_geyser_catalog.build_specs()
    cave_boulder_records, cave_boulder_bundles = cave_boulder_catalog.build_specs()
    menhir_records, menhir_bundles = ancient_menhir_catalog.build_specs()
    head_records, head_bundles = ancient_head_catalog.build_specs()
    tablet_records, tablet_bundles = sanctuary_tablet_catalog.build_specs()
    cloud_records, cloud_bundles = cloud_scenery_catalog.build_specs()
    vent_records, vent_bundles = volcanic_vent_catalog.build_specs()
    conifer_records, conifer_bundles = volcanic_conifer_catalog.build_specs()
    crystal_records, crystal_bundles = cobalt_crystal_catalog.build_specs()
    drop_records, drop_bundles = remastered_drop_marks.build_specs()
    icon_records, icon_bundles = remastered_item_icons.build_specs()
    records = [record, *screen_records, *head_records, *tablet_records, *crystal_records, *conifer_records, *vent_records, *cloud_records, *menhir_records, *cave_boulder_records, *short_palm_records, *corner_palm_records, *palm_records, *sandstone_records, *shrub_records, *cactus_records, *deadwood_records, *biome_records, *water_records, *portal_records, *tree_records, *pillar_records, *drop_records,
               *icon_records]
    bundles = [bundle, *screen_bundles, *head_bundles, *tablet_bundles, *crystal_bundles, *conifer_bundles, *vent_bundles, *cloud_bundles, *menhir_bundles, *cave_boulder_bundles, *short_palm_bundles, *corner_palm_bundles, *palm_bundles, *sandstone_bundles, *shrub_bundles, *cactus_bundles, *deadwood_bundles, *biome_bundles, *water_bundles, *portal_bundles, *tree_bundles, *pillar_bundles, *drop_bundles,
               *icon_bundles]
    records.extend(table_records)
    bundles.extend(table_bundles)
    records.extend(urn_records)
    bundles.extend(urn_bundles)
    records.extend(scroll_records)
    bundles.extend(scroll_bundles)
    records.extend(banner_records)
    bundles.extend(banner_bundles)
    records.extend(rug_records)
    bundles.extend(rug_bundles)
    records.extend(map_records)
    bundles.extend(map_bundles)
    records.extend(wide_map_records)
    bundles.extend(wide_map_bundles)
    records.extend(sign_records)
    bundles.extend(sign_bundles)
    records.extend(geyser_records)
    bundles.extend(geyser_bundles)
    # DAT-derived Restored providers (terrain, icons, particles, sky) are Local content generated on
    # the player's machine (ADR 0004); the Base carries only their LOCAL_ONLY authority rows.
    records = tuple(records)
    bundles = tuple(bundles)
    policy_bytes = authority.BaseAuthorityPolicy.create(
        content_contract_revision=8,
        scope_defaults=(
            # ADR 0027 P3 Restored interface-art icons (spell + item, ~15k targets):
            # one kind-qualified scope authorizes every AC_PORTAL ICON at
            # INTERFACE_ART/RESTORED for Local, instead of thousands of per-target
            # exact overrides (which exceed the policy byte bound). Per-icon coverage
            # is still gated by the catalog -- an icon with no restored provider falls
            # back to Classic via the resolver's downward walk.
            authority.ScopeDefault(
                catalog.Namespace.AC_PORTAL,
                catalog.PresentationFamily.INTERFACE_ART,
                catalog.Rendition.RESTORED,
                authority.AuthorityMode.LOCAL_ONLY,
                kind=catalog.AssetKind.ICON,
            ),
            # Remastered item icons (ADR 0045, "Item icons"): project-authored and shipped in Base, one
            # kind-qualified scope for every AC_PORTAL ICON at INTERFACE_ART/REMASTERED, so the policy
            # does not grow with each promoted batch. An icon with no Remastered provider walks down to
            # its Restored or Classic Local art. The drag marks keep their exact overrides.
            authority.ScopeDefault(
                catalog.Namespace.AC_PORTAL,
                catalog.PresentationFamily.INTERFACE_ART,
                catalog.Rendition.REMASTERED,
                authority.AuthorityMode.BASE_ONLY,
                kind=catalog.AssetKind.ICON,
            ),
            # Restored Characters skins (issue #2718): one kind-qualified scope authorizes every
            # AC_PORTAL SETUP at CHARACTERS/RESTORED for Local; per-Setup coverage is gated by
            # the Local catalog, and a Setup without a skin falls back to its Classic rig.
            authority.ScopeDefault(
                catalog.Namespace.AC_PORTAL,
                catalog.PresentationFamily.CHARACTERS,
                catalog.Rendition.RESTORED,
                authority.AuthorityMode.LOCAL_ONLY,
                kind=catalog.AssetKind.SETUP,
            ),
        ),
        exact_overrides=(
            authority.ExactOverride(
                target_key,
                catalog.PresentationFamily.INTERFACE_ART,
                catalog.Rendition.CLASSIC,
                authority.AuthorityMode.BASE_ONLY,
            ),
            *(authority.ExactOverride(
                biome_target, family, rendition,
                authority.AuthorityMode.BASE_ONLY,
            ) for biome_target, family, rendition in
              biome_p2_catalog.production_authority_targets()),
            *(authority.ExactOverride(
                water_target, family, rendition,
                authority.AuthorityMode.BASE_ONLY,
            ) for water_target, family, rendition in
              water_p2_catalog.production_authority_targets()),
            *(authority.ExactOverride(
                portal_record.target_key, portal_record.family, portal_record.rendition,
                authority.AuthorityMode.BASE_ONLY,
            ) for portal_record in (*screen_records, *head_records, *tablet_records, *crystal_records, *conifer_records, *vent_records, *cloud_records, *menhir_records, *portal_records, *tree_records, *cave_boulder_records, *short_palm_records, *corner_palm_records, *palm_records, *sandstone_records, *shrub_records, *cactus_records, *pillar_records, *deadwood_records, *drop_records)),
            *(authority.ExactOverride(
                prop_record.target_key, prop_record.family, prop_record.rendition,
                authority.AuthorityMode.BASE_ONLY,
                ) for prop_record in (*table_records, *urn_records, *scroll_records, *banner_records, *rug_records, *map_records, *wide_map_records, *sign_records, *geyser_records)),
            *(authority.ExactOverride(
                local_target, family, rendition,
                authority.AuthorityMode.LOCAL_ONLY,
            ) for local_target, family, rendition in
                biome_provider_catalog.production_authority_targets()),
            *(authority.ExactOverride(
                local_target, family, rendition,
                authority.AuthorityMode.LOCAL_ONLY,
              ) for local_target, family, rendition in
                restored_terrain_catalog.production_authority_targets()),
            *(authority.ExactOverride(
                local_target, family, rendition,
                authority.AuthorityMode.LOCAL_ONLY,
              ) for local_target, family, rendition in
                restored_particles_catalog.production_authority_targets()),
            *(authority.ExactOverride(
                local_target, family, rendition,
                authority.AuthorityMode.LOCAL_ONLY,
              ) for local_target, family, rendition in
                restored_sky_catalog.production_authority_targets()),
        ),
    ).canonical_json()
    return records, bundles, {target_key: preimage}, policy_bytes


def authority_policy_bytes(*, authored_runtime_source: Path = _AUTHORED_RUNTIME_SOURCE) -> bytes:
    """The Base authority sidecar build() writes, without building the catalog."""
    return _content(authored_runtime_source)[3]


def build(output: Path, *, authored_runtime_source: Path = _AUTHORED_RUNTIME_SOURCE) -> None:
    if output.parent.resolve() == Path(tempfile.gettempdir()).resolve():
        raise BuildP2BaseError(
            f"output {output} would put the Authored sidecars in the system temp directory, "
            "which every other build there shares; build into a subdirectory of it")
    for name in AUTHORED_RUNTIME_SIDECARS:
        if not (authored_runtime_source / name).is_file():
            raise BuildP2BaseError(
                f"required authored runtime sidecar is missing: {authored_runtime_source / name}")
    records, bundles, preimages, policy_bytes = _content(authored_runtime_source)
    catalog_bytes = catalog_v2.build_catalog(
        records, bundles,
        catalog_v2.cooked_only_representations(records, bundles),
        preimages
    ).data
    representation_policy_bytes = runtime_representation_policy_bytes()
    # P2 proves runtime Base discovery and provider loading, not the production artifact
    # installer. These explicit sentinels keep the source fixture deterministic and avoid
    # claiming to bind cook output. P4 replaces them with post-cook container slots.
    containers = (
        _slot("Mattekar-Windows.pak", b"p2-runtime-proof-pak"),
        _slot("Mattekar-Windows.utoc", b"p2-runtime-proof-utoc"),
        _slot("Mattekar-Windows.ucas", b"p2-runtime-proof-ucas"),
    )
    loose = (
        _slot(authority.SIDECAR_NAME, policy_bytes),
        _slot(representation.SIDECAR_NAME, representation_policy_bytes),
    )
    table = artifact.ArtifactTable(catalog.PackRole.BASE, containers, loose)
    pack = envelope.PackEnvelope.create(
        pack_id=PACK_ID,
        role=catalog.PackRole.BASE,
        producer_id="mattekar-tools",
        producer_version="1.0.0",
        content_contract_min=8,
        content_contract_max=8,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=table.table_hash(),
        provenance=envelope.catalog_provenance(catalog_bytes),
    )
    envelope_bytes = pack.canonical_json()
    manifest = base_manifest.BasePackManifest.create(
        content_contract_revision=8,
        content_contract_min=8,
        content_contract_max=8,
        base_pack_id=PACK_ID,
        base_content_id=pack.value["pack_content_id"],
        envelope=_slot(base_manifest.ENVELOPE_NAME, envelope_bytes),
        catalog_slot=_slot(base_manifest.CATALOG_NAME, catalog_bytes),
        containers=containers,
        loose=loose,
    )
    output.mkdir(parents=True, exist_ok=True)
    (output / base_manifest.MANIFEST_NAME).write_bytes(manifest.canonical_json())
    (output / base_manifest.ENVELOPE_NAME).write_bytes(envelope_bytes)
    (output / base_manifest.CATALOG_NAME).write_bytes(catalog_bytes)
    (output / authority.SIDECAR_NAME).write_bytes(policy_bytes)
    (output / representation.SIDECAR_NAME).write_bytes(representation_policy_bytes)
    authored_sidecars = output.parent / "Authored"
    # These five small manifests describe project-authored runtime packages only. They are checked in
    # beside Base so a release build cannot accidentally depend on a developer's generated AcAssets tree.
    for name in AUTHORED_RUNTIME_SIDECARS:
        source = authored_runtime_source / name
        if not source.is_file():
            raise BuildP2BaseError(f"required authored runtime sidecar is missing: {source}")
        destination = authored_sidecars / name
        if source.resolve() != destination.resolve():
            authored_sidecars.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("ue/Content/Mattekar/Rendition/Base"),
    )
    args = parser.parse_args(argv)
    build(args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
