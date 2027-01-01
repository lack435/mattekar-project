import tempfile
import unittest
from pathlib import Path

from tools.rendition import build_p2_base
from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog
from tools.rendition import install_record_v1 as install
from tools.rendition import production_pack_v1 as production
from tools.rendition import representation_plan_v1 as representation
from tools.biome import p2_catalog as biome_p2_catalog
from tools.biome import provider_catalog_v1 as biome_provider_catalog
from tools.effects import restored_particles_catalog
from tools.environment import restored_sky_catalog
from tools.interface_art import remastered_item_icons
from tools.water import p2_catalog as water_p2_catalog
from tools.world_art import restored_terrain_catalog, desert_cactus_catalog, desert_shrub_catalog
from tools.world_art import temperate_tree_catalog, volcanic_pillar_catalog, volcanic_deadwood_catalog
from tools.world_art import desert_sandstone_catalog, beach_palm_catalog, short_palm_catalog, lichen_pillar_catalog, fringed_bulb_catalog
from tools.world_art import cave_boulder_catalog, ancient_menhir_catalog, cloud_scenery_catalog, corner_palm_catalog, sho_screen_catalog
from tools.world_art import ancient_head_catalog, sanctuary_tablet_catalog
from tools.world_art import sho_table_catalog, sho_urn_catalog, sho_scroll_catalog
from tools.world_art import wai_jhou_sign_catalog
from tools.world_art import amber_geyser_catalog
from tools.harness.optional_inputs import requires_authored_art


_BASE_DIR = (Path(__file__).resolve().parents[2] / "ue" / "Content" /
             "Mattekar" / "Rendition" / "Base")
_SIDECARS = (
    "rendition_manifest.json",
    "rendition_pack.json",
    "rendition_catalog.bin",
    "rendition_authority.json",
    "rendition_representation_policy.json",
)


class P2BaseFixtureTests(unittest.TestCase):
    def test_base_policy_routes_classic_setups_through_runtime(self):
        policy = representation.parse_policy(
            (_BASE_DIR / representation.SIDECAR_NAME).read_bytes())
        target = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x02000001),
        )
        self.assertEqual(
            policy.resolve(target, catalog.PresentationFamily.WORLD_ART,
                           catalog.Rendition.CLASSIC),
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
        )
        other = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x02000002),
        )
        self.assertEqual(
            policy.resolve(other, catalog.PresentationFamily.WORLD_ART,
                           catalog.Rendition.CLASSIC),
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
        )

    def _setup_key(self, did):
        return catalog.AssetKey(
            catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(did))

    def _gfx_obj_key(self, did):
        return catalog.AssetKey(
            catalog.Namespace.AC_PORTAL, catalog.AssetKind.GFX_OBJ,
            catalog.AssetIdentity.did32(did))

    def test_permanent_policy_admits_every_corpus_model(self):
        C = catalog.PresentationFamily.CHARACTERS
        W = catalog.PresentationFamily.WORLD_ART
        CL = catalog.Rendition.CLASSIC
        RUNTIME = representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED
        COOKED = representation.RepresentationPreference.COOKED_ONLY
        scoped = representation.parse_policy(build_p2_base.runtime_representation_policy_bytes())
        for did in (0x02000001, 0x02001A12, 0x0200004E, 0x02FFFFFF):
            with self.subTest(did=f"0x{did:08X}"):
                self.assertEqual(scoped.resolve(self._setup_key(did), C, CL), RUNTIME)
                # A2b-2b: WORLD_ART static mirrored objects are broadened the same way.
                self.assertEqual(scoped.resolve(self._setup_key(did), W, CL), RUNTIME)
        # Landblock building exteriors are separate 0x01 GfxObjs, not EnvCell geometry. The cookless
        # policy must admit those corpus-backed shell models through WORLD_ART as well.
        self.assertEqual(
            scoped.resolve(self._gfx_obj_key(0x01000C1E), W, CL), RUNTIME)
        self.assertEqual(
            scoped.resolve(self._gfx_obj_key(0x01000C1E), C, CL), COOKED)

    def test_a_temp_root_cannot_be_the_output_because_its_sidecars_would_be_shared(self):
        # Authored sidecars land beside the output, so a TemporaryDirectory passed directly
        # puts them in the system temp directory, where parallel builds collide (#3893).
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(build_p2_base.BuildP2BaseError, "system temp"):
                build_p2_base.build(Path(temporary))
            self.assertEqual([], list(Path(temporary).iterdir()))

    def test_authored_runtime_sidecar_root_is_explicit_and_uses_owned_error(self):
        with tempfile.TemporaryDirectory() as temporary:
            missing = Path(temporary) / "missing-authored"
            with self.assertRaises(build_p2_base.BuildP2BaseError):
                build_p2_base.build(
                    Path(temporary) / "base", authored_runtime_source=missing)

    def test_base_authority_admits_the_exact_dormant_biome_local_bundle(self):
        policy = authority.parse(
            (_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        for target, family, rendition in biome_provider_catalog.production_authority_targets():
            with self.subTest(target=target.canonical_bytes().hex()):
                self.assertEqual(
                    policy.resolve(target, family, rendition),
                    authority.AuthorityMode.LOCAL_ONLY,
                )

    def test_base_authority_admits_the_authored_water_bundles(self):
        policy = authority.parse(
            (_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        for target, family, rendition in water_p2_catalog.production_authority_targets():
            with self.subTest(target=target.canonical_bytes().hex()):
                self.assertEqual(
                    policy.resolve(target, family, rendition),
                    authority.AuthorityMode.BASE_ONLY,
                )

    @requires_authored_art
    def test_base_authority_admits_the_cactus_family(self):
        # A catalog entry without Base authority silently falls back to retail.
        policy = authority.parse((_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        records, _ = desert_cactus_catalog.build_specs()
        self.assertTrue(records)
        for record in records:
            with self.subTest(target=record.target_key.canonical_bytes().hex()):
                self.assertEqual(
                    policy.resolve(record.target_key, record.family, record.rendition),
                    authority.AuthorityMode.BASE_ONLY,
                )

    def test_base_authority_admits_restored_terrain_particle_and_sky_targets(self):
        policy = authority.parse(
            (_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        targets = (
            *restored_terrain_catalog.production_authority_targets(),
            *restored_particles_catalog.production_authority_targets(),
            *restored_sky_catalog.production_authority_targets(),
        )
        self.assertEqual(len(targets), 5)
        for target, family, rendition in targets:
            with self.subTest(target=target.canonical_bytes().hex()):
                self.assertEqual(
                    policy.resolve(target, family, rendition),
                    authority.AuthorityMode.LOCAL_ONLY,
                )

    @requires_authored_art
    def test_base_authority_admits_both_giant_shrub_variants(self):
        policy = authority.parse((_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        records, _ = desert_shrub_catalog.build_specs()
        for record in records:
            with self.subTest(target=record.target_key.canonical_bytes().hex()):
                self.assertEqual(policy.resolve(record.target_key,record.family,record.rendition),
                                 authority.AuthorityMode.BASE_ONLY)


@requires_authored_art
class GeneratedBaseTests(unittest.TestCase):
    """The checks that need the whole generated Base, catalog included, share one build of it:
    the catalog is most of the cost, and every other test reads one policy sidecar instead."""

    @classmethod
    def setUpClass(cls):
        temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temporary.cleanup)
        cls.output = Path(temporary.name)
        build_p2_base.build(cls.output / "Base")

    def test_source_controlled_sidecars_match_generated_bytes(self):
        for name in _SIDECARS:
            with self.subTest(name=name):
                self.assertEqual(
                    (_BASE_DIR / name).read_bytes(),
                    (self.output / "Base" / name).read_bytes(),
                )
        for name in build_p2_base.AUTHORED_RUNTIME_SIDECARS:
            with self.subTest(authored=name):
                self.assertEqual(
                    (_BASE_DIR.parent / "Authored" / name).read_bytes(),
                    (self.output / "Authored" / name).read_bytes(),
                )

    def test_catalog_selection_is_reconstructed_from_exact_mtrd_rows(self):
        root = self.output / "Base"
        policy = authority.parse((root / authority.SIDECAR_NAME).read_bytes())
        from tools.world_art import volcanic_conifer_catalog, cobalt_crystal_catalog
        for record in (*sho_scroll_catalog.build_specs()[0], *sho_urn_catalog.build_specs()[0], *sho_table_catalog.build_specs()[0], *sho_screen_catalog.build_specs()[0], *short_palm_catalog.build_specs()[0], *corner_palm_catalog.build_specs()[0], *cave_boulder_catalog.build_specs()[0],
                        *lichen_pillar_catalog.build_specs()[0], *fringed_bulb_catalog.build_specs()[0], *volcanic_conifer_catalog.build_specs()[0], *cobalt_crystal_catalog.build_specs()[0]):
            self.assertEqual(policy.resolve(record.target_key, record.family, record.rendition),
                             authority.AuthorityMode.BASE_ONLY)
        expected = [
            {"object_path": build_p2_base.OBJECT_PATH,
             "expected_class": "/Script/Engine.Texture2D"},
            {"object_path": biome_p2_catalog.PROFILE_PATH,
             "expected_class": "/Script/AcBridge.AcBiomeProfileAsset"},
            {"object_path": biome_p2_catalog.REMASTERED_PROFILE_PATH,
             "expected_class": "/Script/AcBridge.AcBiomeProfileAsset"},
            {"object_path": biome_p2_catalog.MICRO_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.MESO_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.MICRO_VARIANT_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.MESO_VARIANT_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.SHORT_GRASS_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.SPREADING_GRASS_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.BENT_GRASS_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.DESERT_MICRO_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.DESERT_MESO_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.DESERT_SHRUB_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.DESERT_SANDSTONE_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.DESERT_STORY_MESH_PATH,
             "expected_class": "/Script/Engine.StaticMesh"},
            {"object_path": biome_p2_catalog.MATERIAL_PATH,
             "expected_class": "/Script/Engine.MaterialInterface"},
            {"object_path": biome_p2_catalog.MESO_MATERIAL_PATH,
             "expected_class": "/Script/Engine.MaterialInterface"},
            {"object_path": water_p2_catalog.MATERIAL_PATH,
             "expected_class": "/Script/Engine.MaterialInterface"},
            {"object_path":
                "/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored",
             "expected_class": "/Script/Engine.DataAsset"},
            {"object_path":
                "/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Remastered.DA_AcWaterRoute_Remastered",
             "expected_class": "/Script/Engine.DataAsset"},
        ]
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/Biome/P2/{name}.{name}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for name in ("SM_ForestMossRock", "SM_ForestMushrooms",
                         "SM_ForestFallenTwigs", "SM_ForestDenseGrass",
                         "SM_TerrainOutcropPrimary", "SM_TerrainOutcropFlankA",
                         "SM_TerrainOutcropFlankB", "SM_TerrainOutcropStep",
                        "SM_HerbYarrow", "SM_HerbComfrey", "SM_HerbMugwort",
                        "SM_HerbGinseng", "SM_HerbShadowroot", "SM_HerbSoulweed",
                        "SM_HerbDamiana", "SM_HerbMyrrh",
                         "SM_DesertWindGrass", "SM_DesertMineralFragments",
                         "SM_DesertSaltbush", "SM_DesertSpearRosette", "SM_DesertWildflowers",
                         "SM_DesertCurledLeafLitter", "SM_DesertRootFragments", "SM_DesertIronstoneChips",
                         "SM_DesertSpreadingGrass", "SM_DesertSeedheadGrass", "SM_HerbWormwood", "SM_DesertPalmFrondLitter", "SM_DesertWeatheredSlab", "SM_DesertQuartzCluster", "SM_DesertDeadScrub"))
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/"
                "StaticMeshes/forest-tall-fern-v3.forest-tall-fern-v3",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/Biome/P2/SM_{name}.SM_{name}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for _, name in
            (*biome_p2_catalog.HOLTBURG_COVER_ASSETS,*biome_p2_catalog.SNOW_CORNER_ASSETS,*biome_p2_catalog.SNOW_FOLLOWON_ASSETS,
             *biome_p2_catalog.VOLCANIC_RELIEF_ASSETS))
        expected.append({
            "object_path": "/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/"
                "MI_VolcanicFractureRelief.MI_VolcanicFractureRelief",
            "expected_class": "/Script/Engine.MaterialInterface",
          })
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/Biome/P2/{name}.{name}",
            "expected_class": "/Script/Engine.MaterialInterface",
        } for name in ("M_BiomeStone", "M_BiomeTundraStone", "M_BiomeBark"))
        expected.append({
            "object_path": "/Game/Mattekar/RuntimeContent/Effects/PortalSpace/"
                "SM_RemasteredPortalSpace_Prototype.SM_RemasteredPortalSpace_Prototype",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": f"/Game/Mattekar/RuntimeContent/M_AcPortal{name}.M_AcPortal{name}",
            "expected_class": "/Script/Engine.MaterialInterface",
        } for name in ("Backdrop", "Composite", "Warp", "Dissolve"))
        expected.extend({
            "object_path": volcanic_deadwood_catalog.mesh_path(size),
            "expected_class": "/Script/Engine.StaticMesh",
        } for size in volcanic_deadwood_catalog.SETUPS)
        expected.extend({
            "object_path": volcanic_pillar_catalog.mesh_path(size),
            "expected_class": "/Script/Engine.StaticMesh",
        } for size in volcanic_pillar_catalog.SETUPS)
        expected.extend({
            "object_path": desert_cactus_catalog.mesh_path(size),
            "expected_class": "/Script/Engine.StaticMesh",
        } for size in desert_cactus_catalog.SETUPS)
        expected.append({
            "object_path": desert_shrub_catalog.MESH_PATH,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": beach_palm_catalog.MESH_PATH,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": beach_palm_catalog.MESH_PATH_B,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({"object_path": sho_screen_catalog.MESH_PATH,
                         "expected_class": "/Script/Engine.StaticMesh"})
        expected.append({"object_path": sho_table_catalog.MESH_PATH,
                         "expected_class": "/Script/Engine.StaticMesh"})
        expected.append({"object_path": sho_urn_catalog.MESH_PATH,
                         "expected_class": "/Script/Engine.StaticMesh"})
        expected.extend({"object_path": path+'.'+path.rsplit('/',1)[1],
                         "expected_class": "/Script/Engine.StaticMesh"}
                        for path in sho_scroll_catalog.MESHES.values())
        expected.append({
            "object_path": corner_palm_catalog.MESH_PATH,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": path,
            "expected_class": "/Script/Engine.StaticMesh",
        } for path in set(cave_boulder_catalog.ROUTES.values()))
        from tools.world_art import volcanic_vent_catalog, volcanic_conifer_catalog, cobalt_crystal_catalog
        expected.extend({"object_path": cobalt_crystal_catalog.mesh_path(name),
                         "expected_class": "/Script/Engine.StaticMesh"}
                        for name in cobalt_crystal_catalog.CORES.values())
        expected.extend({"object_path": cobalt_crystal_catalog.variant_mesh_path(identity),
                         "expected_class": "/Script/Engine.StaticMesh"}
                        for identity in cobalt_crystal_catalog.ORIGIN_VARIANTS)
        expected.append({
            "object_path": volcanic_conifer_catalog.MESH_PATH,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": volcanic_vent_catalog.MESH_PATH,
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": short_palm_catalog.mesh_path(family),
            "expected_class": "/Script/Engine.StaticMesh",
        } for family in short_palm_catalog.FAMILIES)
        expected.extend({
            "object_path": desert_sandstone_catalog.mesh_path(asset),
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in desert_sandstone_catalog.validate_source()['assets'])
        for family in (lichen_pillar_catalog,fringed_bulb_catalog):
            expected.extend({
                "object_path": family.mesh_path(asset),
                "expected_class": "/Script/Engine.StaticMesh",
            } for asset in set(family.ROUTES.values()))
        expected.extend({"object_path": spec['mesh'],
                         "expected_class": "/Script/Engine.StaticMesh"}
                        for spec in ancient_head_catalog.variants().values())
        expected.append({'object_path':sanctuary_tablet_catalog.MESH_PATH,
                         'expected_class':'/Script/Engine.StaticMesh'})
        expected.append({"object_path": wai_jhou_sign_catalog.MESH,
                         "expected_class": "/Script/Engine.StaticMesh"})
        expected.extend({"object_path": mesh, "expected_class": "/Script/Engine.StaticMesh"}
                        for mesh in set(amber_geyser_catalog.ROUTES.values()))
        expected.extend({
            "object_path": ancient_menhir_catalog.mesh_path(asset),
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ancient_menhir_catalog.FORMS)
        expected.extend({
            "object_path": cloud_scenery_catalog.mesh_path(setup),
            "expected_class": "/Script/Engine.StaticMesh",
        } for setup in cloud_scenery_catalog.ROUTES)
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWall{name}.SM_VolcanicWall{name}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for name in ("Crown", "Ribbon", "Shelf", "Split"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/TemperateBroadleaf/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("temperate-wind-broadleaf", "temperate-wind-broadleaf-west"))
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/JungleCanopy/jungle-canopy/"
                           "StaticMeshes/jungle-canopy.jungle-canopy",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/OlthoiSpire/olthoi-spire/"
                           "StaticMeshes/olthoi-spire.olthoi-spire",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/HookedVolcanic/hooked-volcanic/"
                           "StaticMeshes/hooked-volcanic.hooked-volcanic",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/IceTrees/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("ice-cleft", "ice-sail", "ice-ledge", "ice-antler", "ice-antler-floe", "ice-sail-floe"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/LavenderPrisms/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("lavender-prisms", "lavender-prisms-v1", "lavender-prisms-v2"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/SeaIce/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("berg-tower", "berg-divide", "berg-saddle", "berg-rifts",
                        "floe-pan", "floe-raft", "floe-ridge"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/SilkWebs/silk-{name}/StaticMeshes/silk-{name}.silk-{name}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for name in ("veil", "left", "right", "bank", "rise", "arch", "net", "fork", "wide-a", "wide-b",
                       "small-b", "wide-c", "small-c", "small-a", "screen"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/SilkPods/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("cocoon-pod", "cocoon-rest", "cocoon-standing"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/SnowRocks/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("snow-crag-pair", "snow-crag", "floe-crag-pair", "floe-bluff-pair", "floe-crag"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/DarkCrags/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("violet-spike", "banded-spike", "moss-crater"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/DungeonSpikes/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for base in ("flowstone-tooth", "slate-wedge")
          for asset in (base, base + "-v1", base + "-v2"))
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/SnowTrees/darkmoss-fir/"
                           "StaticMeshes/darkmoss-fir.darkmoss-fir",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/RedGiants/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in ("red-snag", "red-spire", "red-spire-v1", "red-spire-v2", "red-fir"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/GiantFlowers/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.GIANT_FLOWERS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/RibbedPods/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.RIBBED_PODS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/HangingRoots/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.HANGING_ROOTS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/SceneryAssemblies/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.SCENERY_ASSEMBLIES.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/TornHangings/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in set(temperate_tree_catalog.TORN_HANGINGS.values()))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/MuralSlabs/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.MURAL_SLABS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/Coverings/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.COVERINGS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/ForgedGrates/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in dict.fromkeys(temperate_tree_catalog.FORGED_GRATES.values()))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/VolcanicRims/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.VOLCANIC_RIMS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/PierTimber/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.PIER_TIMBER.values())
        expected.append({"object_path": temperate_tree_catalog.CHESS_COURT_PATH,
                         "expected_class": "/Script/Engine.StaticMesh"})
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/FormalGarden/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.FORMAL_GARDEN.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/WeddingGarden/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for _, asset, _ in temperate_tree_catalog.wedding_garden_variants())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/RailFurnishings/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in dict.fromkeys(temperate_tree_catalog.RAIL_FURNISHINGS.values()))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/Stains/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.STAINS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/WallMurals/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.WALL_MURALS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/BankPlants/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.BANK_PLANTS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/NaturalDeadwood/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.NATURAL_DEADWOOD.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/PaleCliffs/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.PALE_CLIFFS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/MossBlocks/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in map(temperate_tree_catalog.moss_mesh_name, temperate_tree_catalog.MOSS_BLOCKS))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/{folder}/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for folder, asset in temperate_tree_catalog.DRY_BROADLEAVES.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/TallForks/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in temperate_tree_catalog.TALL_FORKS.values())
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/TemperateCorner/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset in (*(temperate_tree_catalog.CORNER_CONIFERS |
                          temperate_tree_catalog.CORNER_FOLIAGE).values(),
                        "temperate-small-twin-broadleaf-east", "temperate-twin-trunk-broadleaf-east",
                        "temperate-marae-broadleaf-west", "temperate-green-birch-east",
                        "temperate-autumn-birch-east", "temperate-woodland-broadleaf-tree-east",
                        "temperate-forked-weeping-tree-v1"))
        expected.extend({
            "object_path": f"/Game/Mattekar/Rendition/WorldArt/TemperateCorner/{asset}/StaticMeshes/{asset}.{asset}",
            "expected_class": "/Script/Engine.StaticMesh",
        } for asset, _setup, _variant in temperate_tree_catalog.CORNER_PLACEMENT_VARIANTS)
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-small-bent-evergreen-tree-v1/"
                "StaticMeshes/temperate-small-bent-evergreen-tree-v1.temperate-small-bent-evergreen-tree-v1",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/AcademyFern/academy-low-open-fern/"
                "StaticMeshes/academy-low-open-fern.academy-low-open-fern",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/UprightFern/temperate-upright-fern-v1/"
                "StaticMeshes/temperate-upright-fern-v1.temperate-upright-fern-v1",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/AcademyBanner/academy-hanging-banner/"
                "StaticMeshes/academy-hanging-banner.academy-hanging-banner",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/Dungeons/AcademyRug/academy-ochre-rug/"
                "StaticMeshes/academy-ochre-rug.academy-ochre-rug",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/Dungeons/AcademyWorldMap/academy-world-map/"
                "StaticMeshes/academy-world-map.academy-world-map",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.append({
            "object_path": "/Game/Mattekar/Rendition/WorldArt/Dungeons/AcademyWideMap/academy-wide-map/"
                "StaticMeshes/academy-wide-map.academy-wide-map",
            "expected_class": "/Script/Engine.StaticMesh",
        })
        expected.extend({
            "object_path": f"/Game/Mattekar/UI/DropMarks/T_Drop_{name}.T_Drop_{name}",
            "expected_class": "/Script/Engine.Texture2D",
        } for name in ("accept", "refuse", "drop_in", "shortcut_plus"))
        expected.extend({
            "object_path": remastered_item_icons.texture_path(icon["did"]),
            "expected_class": "/Script/Engine.Texture2D",
        } for icon in remastered_item_icons.validate_source()["textures"])
        expected.sort(key=lambda row: row["object_path"].encode("ascii"))
        self.assertEqual(
            production._catalog_selection_objects(
                (root / install.CATALOG_NAME).read_bytes()),
            expected,
        )


if __name__ == "__main__":
    unittest.main()
