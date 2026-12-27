"""Production Base Classic-none and Remastered records for ADR 0030."""

from __future__ import annotations

import hashlib

from tools.rendition import catalog_v1 as catalog


CLASSIC_RECIPE_ID = "adr0030-p2-classic-none"
REMASTERED_RECIPE_ID = "adr0030-r3-remastered-temperate-desert-authored"
CLASSIC_PROFILE_PATH = "/Game/Mattekar/Rendition/Biome/P2/DA_ClassicNone.DA_ClassicNone"
# Kept as the Classic row alias for callers that select the historical P2 record.
PROFILE_PATH = CLASSIC_PROFILE_PATH
REMASTERED_PROFILE_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered."
    "DA_TemperateRemastered"
)
MICRO_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroComposite."
    "SM_ForestMicroComposite"
)
# The fern clumps are authored World Art with the forest tall fern's surface and wind (#4298 follow-up).
MESO_MESH_PATH = (
    "/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/"
    "forest-fern-clump-v2.forest-fern-clump-v2"
)
MESO_MATERIAL_PATH = (
    "/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern"
)
MICRO_VARIANT_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroCompositeB."
    "SM_ForestMicroCompositeB"
)
MESO_VARIANT_MESH_PATH = (
    "/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-b-v2/StaticMeshes/"
    "forest-fern-clump-b-v2.forest-fern-clump-b-v2"
)
SHORT_GRASS_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_ForestShortGrass."
    "SM_ForestShortGrass"
)
SHORT_GRASS_SPECIES_KEY = "species/short-grass"
SPREADING_GRASS_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_ForestSpreadingGrass."
    "SM_ForestSpreadingGrass"
)
BENT_GRASS_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_ForestBentGrass.SM_ForestBentGrass"
)
MATERIAL_PATH = "/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage.M_BiomeFoliage"
DESERT_MICRO_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_DesertMicroComposite."
    "SM_DesertMicroComposite"
)
DESERT_MESO_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump."
    "SM_DesertDryTuftClump"
)
DESERT_SHRUB_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryShrubCluster."
    "SM_DesertDryShrubCluster"
)
DESERT_SANDSTONE_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_DesertSandstoneShards."
    "SM_DesertSandstoneShards"
)
DESERT_STORY_MESH_PATH = (
    "/Game/Mattekar/Rendition/Biome/P2/SM_DesertStoryScatter."
    "SM_DesertStoryScatter"
)
MAXIMUM_AUTHORED_FINE_HEIGHT_METERS = 1.0
HOLTBURG_COVER_ASSETS = (("holtburg-dry-grass", "HoltburgDryGrass"),
                        ("holtburg-creeping-weed", "HoltburgCreepingWeed"),
                        ("holtburg-fine-grass", "HoltburgFineGrass"),
                        ("holtburg-white-flowers", "HoltburgWhiteFlowers"),
                        ("holtburg-hillside-scrub", "HoltburgHillsideScrub"))
SNOW_CORNER_ASSETS = (
    ("tundra-wind-grass", "TundraWindGrass"),
    ("tundra-seed-sedge", "TundraSeedSedge"),
    ("tundra-dwarf-willow", "TundraDwarfWillow"),
    ("tundra-juniper-mat", "TundraJuniperMat"),
    ("tundra-loose-gravel", "TundraLooseGravel"),
    ("tundra-conifer-litter", "TundraConiferLitter"),
    ("tundra-ribbon-grass", "TundraRibbonGrass"),
    ("tundra-frost-reed", "TundraFrostReed"),
    ("tundra-cushion-grass", "TundraCushionGrass"),
)
SNOW_FOLLOWON_ASSETS = (
    ("tundra-embedded-slate", "TundraEmbeddedSlate"),
    ("tundra-scree-cluster", "TundraScreeCluster"),
    ("herb-bistort", "HerbBistort"),
    ("herb-eyebright", "HerbEyebright"),
    ("tundra-willow-thicket", "TundraWillowThicket"),
)
VOLCANIC_RELIEF_ASSETS = tuple(('volcanic-fracture-'+name.lower(), 'VolcanicFracture'+name)
    for name in ('Shelf','Crown','Ribbon','Split','Flakes'))
VOLCANIC_WALL_ASSETS = tuple(('volcanic-wall-'+name.lower(), 'VolcanicWall'+name)
    for name in ('Shelf','Crown','Ribbon','Split'))
HILLSIDE_OUTCROP_ASSETS = (
    ("terrain-outcrop-primary", "TerrainOutcropPrimary"),
    ("terrain-outcrop-flank-a", "TerrainOutcropFlankA"),
    ("terrain-outcrop-flank-b", "TerrainOutcropFlankB"),
    ("terrain-outcrop-step", "TerrainOutcropStep"),
)


def _key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.ENVIRONMENT_PROFILE,
        catalog.AssetIdentity.project_slug(slug),
    )


TARGET_KEY = _key("biome-dressing")
CLASSIC_BUNDLE_KEY = _key("biome-dressing-classic-base")
REMASTERED_BUNDLE_KEY = _key("biome-dressing-remastered-base")


def _digest(*values: str) -> bytes:
    return hashlib.sha256("\0".join(values).encode("ascii")).digest()


def _record(
        slug: str, target_key: catalog.AssetKey, rendition: catalog.Rendition,
        bundle_key: catalog.AssetKey, contract: str, expected_class: str,
        path: str, recipe_id: str, recipe_revision: int = 1) -> catalog.RecordSpec:
    # Project-authored payload bytes are already bound by their source-control
    # provenance and by packaged-artifact hashes. Runtime catalog identity tracks
    # the stable semantic lineage so ordinary art revisions do not cascade through
    # every Base sidecar when no Local pack declares a capability dependency.
    source_hash = _digest(recipe_id, contract, path, "source-v1")
    authoring_hash = _digest(recipe_id, contract, path, "authoring-v1")
    return catalog.RecordSpec(
        payload_key=_key(slug + "-payload"),
        target_key=target_key,
        family=catalog.PresentationFamily.ENVIRONMENT,
        rendition=rendition,
        expected_class=expected_class,
        paths=(path,),
        bundle_key=bundle_key,
        source_hash=source_hash,
        authoring_hash=authoring_hash,
        recipe_id=recipe_id,
        recipe_revision=recipe_revision,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
        license_id="MIT",
        relation=catalog.ProvidesRelation.BUNDLE_PART,
        provides_contract=contract,
        provides_contract_revision=1,
    )


def _classic_records() -> tuple[catalog.RecordSpec, ...]:
    """The single Classic-none profile record."""
    return (_record(
        "biome-dressing-classic-none", TARGET_KEY, catalog.Rendition.CLASSIC,
        CLASSIC_BUNDLE_KEY, "BiomeClassicNoneV1",
        "/Script/AcBridge.AcBiomeProfileAsset", CLASSIC_PROFILE_PATH,
        CLASSIC_RECIPE_ID,
    ),)


def _classic_bundle(
        classic_records: tuple[catalog.RecordSpec, ...],
        classic_requested: tuple[catalog.Rendition, ...]) -> catalog.BundleSpec:
    """The Classic Base bundle over the Classic records."""
    return catalog.BundleSpec(
        key=CLASSIC_BUNDLE_KEY,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=1 << int(catalog.PresentationFamily.ENVIRONMENT),
        members=tuple(sorted(
            (catalog.BundleMemberSpec(record.core_id()) for record in classic_records),
            key=lambda member: (int(member.kind), member.record_core_id),
        )),
        compatibility=(catalog.CompatibilitySpec(
            classic_requested, classic_requested),),
        recipe_id=CLASSIC_RECIPE_ID,
        recipe_revision=1,
    )


def _remastered_cover_rows() -> tuple[catalog.RecordSpec, ...]:
    """Remastered cover-kit meshes from the asset tables, then the desert and herb cover rows."""
    return (
        *(_record(
            "biome-dressing-remastered-"+asset, _key("biome-remastered-"+asset),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "Biome"+name+"MeshV1", "/Script/Engine.StaticMesh",
            f"/Game/Mattekar/Rendition/Biome/P2/SM_{name}.SM_{name}",
            REMASTERED_RECIPE_ID, 1,
        ) for asset,name in (*HOLTBURG_COVER_ASSETS,*SNOW_CORNER_ASSETS,*SNOW_FOLLOWON_ASSETS,*VOLCANIC_RELIEF_ASSETS,*VOLCANIC_WALL_ASSETS)),
        _record(
            'biome-dressing-remastered-volcanic-relief-material',
            _key('biome-remastered-volcanic-relief-material'), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, 'BiomeVolcanicReliefMaterialV1', '/Script/Engine.MaterialInterface',
            '/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/MI_VolcanicFractureRelief.MI_VolcanicFractureRelief',
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-saltbush", _key("biome-remastered-desert-saltbush"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertSaltbushMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertSaltbush.SM_DesertSaltbush",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-spear-rosette", _key("biome-remastered-desert-spear-rosette"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertSpearRosetteMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpearRosette.SM_DesertSpearRosette",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-wildflowers", _key("biome-remastered-desert-wildflowers"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertWildflowersMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertWildflowers.SM_DesertWildflowers",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-curled-leaf-litter", _key("biome-remastered-desert-curled-leaf-litter"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertCurledLeafLitterMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertCurledLeafLitter.SM_DesertCurledLeafLitter",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-root-fragments", _key("biome-remastered-desert-root-fragments"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertRootFragmentsMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertRootFragments.SM_DesertRootFragments",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-ironstone-chips", _key("biome-remastered-desert-ironstone-chips"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertIronstoneChipsMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertIronstoneChips.SM_DesertIronstoneChips",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-spreading-grass", _key("biome-remastered-desert-spreading-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertSpreadingGrassMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpreadingGrass.SM_DesertSpreadingGrass",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-seedhead-grass", _key("biome-remastered-desert-seedhead-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertSeedheadGrassMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertSeedheadGrass.SM_DesertSeedheadGrass",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-wormwood", _key("biome-remastered-herb-wormwood"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeHerbWormwoodMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbWormwood.SM_HerbWormwood",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-palm-frond-litter", _key("biome-remastered-desert-palm-frond-litter"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertPalmFrondLitterMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertPalmFrondLitter.SM_DesertPalmFrondLitter",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-weathered-slab", _key("biome-remastered-desert-weathered-slab"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertWeatheredSlabMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertWeatheredSlab.SM_DesertWeatheredSlab",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-quartz-cluster", _key("biome-remastered-desert-quartz-cluster"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertQuartzClusterMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertQuartzCluster.SM_DesertQuartzCluster",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-dead-scrub", _key("biome-remastered-desert-dead-scrub"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertDeadScrubMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertDeadScrub.SM_DesertDeadScrub",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-damiana", _key("biome-remastered-herb-damiana"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeHerbDamianaMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbDamiana.SM_HerbDamiana",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-myrrh", _key("biome-remastered-herb-myrrh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeHerbMyrrhMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbMyrrh.SM_HerbMyrrh",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-wind-grass", _key("biome-remastered-desert-wind-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertWindGrassMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertWindGrass.SM_DesertWindGrass",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-desert-mineral-fragments", _key("biome-remastered-desert-mineral-fragments"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertMineralFragmentsMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_DesertMineralFragments.SM_DesertMineralFragments",
            REMASTERED_RECIPE_ID, 1,
        ),
    )


def _remastered_herb_forest_rows() -> tuple[catalog.RecordSpec, ...]:
    """Remastered herb and forest meshes and the shared stone/bark materials."""
    return (
        _record(
            "biome-dressing-remastered-herb-yarrow",
            _key("biome-remastered-herb-yarrow"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbYarrowMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbYarrow.SM_HerbYarrow",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-comfrey",
            _key("biome-remastered-herb-comfrey"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbComfreyMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbComfrey.SM_HerbComfrey",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-mugwort",
            _key("biome-remastered-herb-mugwort"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbMugwortMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbMugwort.SM_HerbMugwort",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-ginseng",
            _key("biome-remastered-herb-ginseng"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbGinsengMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbGinseng.SM_HerbGinseng",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-shadowroot",
            _key("biome-remastered-herb-shadowroot"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbShadowrootMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbShadowroot.SM_HerbShadowroot",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-herb-soulweed",
            _key("biome-remastered-herb-soulweed"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeHerbSoulweedMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_HerbSoulweed.SM_HerbSoulweed",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-forest-tall-fern",
            _key("biome-remastered-forest-tall-fern"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeForestTallFernMeshV1", "/Script/Engine.StaticMesh",
            # Authored World Art with its own surface and wind (#4234), not a P2 corner accent.
            "/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/StaticMeshes/"
            "forest-tall-fern-v3.forest-tall-fern-v3",
            REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-forest-moss-rock",
            _key("biome-remastered-forest-moss-rock"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeForestMossRockMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock",
            REMASTERED_RECIPE_ID, 3,
        ),
        _record(
            "biome-dressing-remastered-forest-mushrooms",
            _key("biome-remastered-forest-mushrooms"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeForestMushroomsMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_ForestMushrooms.SM_ForestMushrooms",
            REMASTERED_RECIPE_ID, 3,
        ),
        _record(
            "biome-dressing-remastered-forest-fallen-twigs",
            _key("biome-remastered-forest-fallen-twigs"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeForestFallenTwigsMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_ForestFallenTwigs.SM_ForestFallenTwigs",
            REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-dense-grass",
            _key("biome-remastered-dense-grass"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeDenseGrassMeshV1", "/Script/Engine.StaticMesh",
            "/Game/Mattekar/Rendition/Biome/P2/SM_ForestDenseGrass.SM_ForestDenseGrass",
            REMASTERED_RECIPE_ID, 3,
        ),
        _record(
            "biome-dressing-remastered-stone-material",
            _key("biome-remastered-stone-material"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeStoneMaterialV1", "/Script/Engine.MaterialInterface",
            "/Game/Mattekar/Rendition/Biome/P2/M_BiomeStone.M_BiomeStone",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-tundra-stone-material",
            _key("biome-remastered-tundra-stone-material"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeTundraStoneMaterialV1", "/Script/Engine.MaterialInterface",
            "/Game/Mattekar/Rendition/Biome/P2/M_BiomeTundraStone.M_BiomeTundraStone",
            REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-bark-material",
            _key("biome-remastered-bark-material"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeBarkMaterialV1", "/Script/Engine.MaterialInterface",
            "/Game/Mattekar/Rendition/Biome/P2/M_BiomeBark.M_BiomeBark",
            REMASTERED_RECIPE_ID, 1,
        ),
    )


def _remastered_base_rows() -> tuple[catalog.RecordSpec, ...]:
    """The Remastered profile and the base micro/meso, grass and desert kit meshes/materials."""
    return (
        _record(
            "biome-dressing-remastered-profile", TARGET_KEY,
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeRemasteredProfileV1", "/Script/AcBridge.AcBiomeProfileAsset",
            REMASTERED_PROFILE_PATH, REMASTERED_RECIPE_ID, 18,
        ),
        _record(
            "biome-dressing-remastered-micro-mesh", _key("biome-remastered-micro-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeMicroMeshV1", "/Script/Engine.StaticMesh", MICRO_MESH_PATH,
            REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-micro-material",
            _key("biome-remastered-micro-material"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeMicroMaterialV1",
            "/Script/Engine.MaterialInterface", MATERIAL_PATH, REMASTERED_RECIPE_ID,
            5,
        ),
        _record(
            "biome-dressing-remastered-meso-mesh", _key("biome-remastered-meso-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeMesoMeshV1", "/Script/Engine.StaticMesh", MESO_MESH_PATH,
            REMASTERED_RECIPE_ID, 5,
        ),
        _record(
            "biome-dressing-remastered-micro-mesh-b",
            _key("biome-remastered-micro-mesh-b"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeMicroMeshVariantV1", "/Script/Engine.StaticMesh",
            MICRO_VARIANT_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-meso-mesh-b",
            _key("biome-remastered-meso-mesh-b"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeMesoMeshVariantV1", "/Script/Engine.StaticMesh",
            MESO_VARIANT_MESH_PATH, REMASTERED_RECIPE_ID, 5,
        ),
        _record(
            "biome-dressing-remastered-pcg-short-grass",
            _key("biome-remastered-pcg-short-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomePcgShortGrassMeshV1", "/Script/Engine.StaticMesh",
            SHORT_GRASS_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-spreading-grass",
            _key("biome-remastered-spreading-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeSpreadingGrassMeshV1", "/Script/Engine.StaticMesh",
            SPREADING_GRASS_MESH_PATH, REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-bent-grass",
            _key("biome-remastered-bent-grass"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeBentGrassMeshV1", "/Script/Engine.StaticMesh",
            BENT_GRASS_MESH_PATH, REMASTERED_RECIPE_ID, 1,
        ),
        _record(
            "biome-dressing-remastered-meso-material",
            _key("biome-remastered-meso-material"), catalog.Rendition.REMASTERED,
            REMASTERED_BUNDLE_KEY, "BiomeMesoMaterialV1",
            "/Script/Engine.MaterialInterface", MESO_MATERIAL_PATH, REMASTERED_RECIPE_ID,
            6,
        ),
        _record(
            "biome-dressing-remastered-desert-micro-mesh",
            _key("biome-remastered-desert-micro-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertMicroMeshV1", "/Script/Engine.StaticMesh",
            DESERT_MICRO_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-desert-meso-mesh",
            _key("biome-remastered-desert-meso-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertMesoMeshV1", "/Script/Engine.StaticMesh",
            DESERT_MESO_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-desert-shrub-mesh",
            _key("biome-remastered-desert-shrub-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertShrubMeshV1", "/Script/Engine.StaticMesh",
            DESERT_SHRUB_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-desert-sandstone-mesh",
            _key("biome-remastered-desert-sandstone-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertSandstoneMeshV1", "/Script/Engine.StaticMesh",
            DESERT_SANDSTONE_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
        _record(
            "biome-dressing-remastered-desert-story-mesh",
            _key("biome-remastered-desert-story-mesh"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY,
            "BiomeDesertStoryMeshV1", "/Script/Engine.StaticMesh",
            DESERT_STORY_MESH_PATH, REMASTERED_RECIPE_ID, 4,
        ),
    )


def _remastered_bundle(
        remastered_rows: tuple[catalog.RecordSpec, ...],
        classic_requested: tuple[catalog.Rendition, ...]) -> catalog.BundleSpec:
    """The Remastered Base bundle: Remastered environment, Classic for every other family."""
    remastered_requested = list(classic_requested)
    remastered_requested[int(catalog.PresentationFamily.ENVIRONMENT)] = (
        catalog.Rendition.REMASTERED)
    remastered_compatibility = catalog.CompatibilitySpec(
        tuple(remastered_requested), tuple(remastered_requested))
    return catalog.BundleSpec(
        key=REMASTERED_BUNDLE_KEY,
        rendition=catalog.Rendition.REMASTERED,
        family_mask=1 << int(catalog.PresentationFamily.ENVIRONMENT),
        members=tuple(sorted(
            (catalog.BundleMemberSpec(record.core_id()) for record in remastered_rows),
            key=lambda member: (int(member.kind), member.record_core_id),
        )),
        compatibility=(remastered_compatibility,),
        recipe_id=REMASTERED_RECIPE_ID,
        recipe_revision=20,
    )


def build_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    classic_records = _classic_records()
    classic_requested = tuple(
        catalog.Rendition.CLASSIC for _ in catalog.PresentationFamily)
    classic_bundle = _classic_bundle(classic_records, classic_requested)

    remastered_rows = (
        _remastered_cover_rows() + _remastered_herb_forest_rows() + _remastered_base_rows())
    remastered_rows += tuple(
        _record(
            f"biome-dressing-remastered-{slug}", _key(f"biome-remastered-{slug}"),
            catalog.Rendition.REMASTERED, REMASTERED_BUNDLE_KEY, f"Biome{name}MeshV1",
            "/Script/Engine.StaticMesh",
            f"/Game/Mattekar/Rendition/Biome/P2/SM_{name}.SM_{name}",
            REMASTERED_RECIPE_ID, 1,
        )
        for slug, name in HILLSIDE_OUTCROP_ASSETS
    )
    remastered_bundle = _remastered_bundle(remastered_rows, classic_requested)
    records = classic_records + remastered_rows
    return records, (classic_bundle, remastered_bundle)


def production_authority_targets():
    records, _ = build_specs()
    return tuple((record.target_key, record.family, record.rendition) for record in records)
