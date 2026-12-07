import hashlib
import json
import math
import re
import tempfile
import unittest
from pathlib import Path

from tools.biome import corner_accents_v1 as corner_accents
from tools.biome import desert_corner_v1 as desert_corner
from tools.biome import p2_catalog, production_v1, provider_catalog_v1
from tools.harness.optional_inputs import requires_authored_art
from tools.rendition import catalog_v1 as catalog


ROOT = Path(__file__).resolve().parents[2]
# The reviewed bindings the biome producer copies into every Local set.
_REVIEWED_BINDINGS = ROOT / "tools" / "biome" / "data" / "species_bindings_v1.json"


# --- species-mirror C++ scraping -------------------------------------------------
# test_ue_authored_species_sets_match_the_production_profiles is a mirror check: the
# same species keys are hand-maintained in three places (the Python profiles, the P2
# asset-generation commandlet, and the runtime provider plan), and this parser pulls
# the two C++ copies out for an assertEqual against the Python source of truth. The
# scrape is anchored to markers in the C++; a refactor of that C++ moves the anchors.
# These helpers fail loudly -- naming the missing anchor and the file -- so such a
# refactor reports "update the mirror parser", instead of a bare ValueError/IndexError
# that reads like a bug in the test. The set-equality below still catches real drift
# (a species added to one copy and not another). Retiring the scrape entirely -- both
# C++ sides reading a shared data file -- is the deeper fix (issue #1225); it is a
# runtime change deferred to whenever the species contract is next touched.

_SPECIES_LITERAL = re.compile(r'TEXT\("(species/[^"\\]+)"\)')
_TEXT_NAME = re.compile(r'TEXT\("([^"\\]+)"\)')


class _MirrorParseError(AssertionError):
    """A C++ anchor the species mirror depends on has moved or vanished."""


def _find(text, marker, source):
    index = text.find(marker)
    if index < 0:
        raise _MirrorParseError(
            f"{source}: anchor {marker!r} not found -- update the species mirror parser")
    return index


def _between(text, start, end, *, source):
    """The slice from marker ``start`` to marker ``end`` (each the first occurrence)."""
    lo = _find(text, start, source)
    hi = _find(text, end, source)
    if hi <= lo:
        raise _MirrorParseError(
            f"{source}: anchor {end!r} does not follow {start!r} -- update the species mirror parser")
    return text[lo:hi]


def _after(text, marker, *, source):
    """Everything after the first occurrence of ``marker``."""
    index = _find(text, marker, source)
    return text[index + len(marker):]


def _array(text, marker, *, source, closer="};"):
    """The initializer body between ``marker`` and the next ``closer``."""
    body = _after(text, marker, source=source)
    end = body.find(closer)
    if end < 0:
        raise _MirrorParseError(
            f"{source}: no closing {closer!r} after {marker!r} -- update the species mirror parser")
    return body[:end]


def _outcrop_species(text, *, source):
    """Expand the two bounded C++ loops that declare the terrain-fitted derivatives."""
    if 'volcanic-wall-outcrop-%02d-%d' not in text:
        return set()
    bounds = []
    for variable in ('Formation', 'Ledge'):
        values = set(re.findall(
            rf'for\s*\(int32 {variable} = 0; {variable} < (\d+); \+\+{variable}\)', text))
        if len(values) != 1:
            raise _MirrorParseError(f'{source}: ambiguous {variable} bounds in outcrop species')
        bounds.append(int(values.pop()))
    return {f'species/volcanic-wall-outcrop-{formation:02d}-{ledge}'
            for formation in range(bounds[0]) for ledge in range(bounds[1])}


def parse_commandlet_species(text, *, source):
    """Species keys the P2 asset-generation commandlet binds into the profiles."""
    section = (
        _between(text, "void AddGroundcoverBindings",
                 "UAcBiomeProfileAsset* BuildProfile", source=source)
        + _between(text, "Profile->MicroSpeciesKeys =",
                   "Profile->MicroMesh =", source=source)
        + _between(text, "Profile->MesoSpeciesKeys =",
                   "Profile->MesoMesh =", source=source)
    )
    species = set(_SPECIES_LITERAL.findall(section))
    species.discard("species/")
    species.discard("species/volcanic-wall-")
    species.discard("species/volcanic-wall-outcrop-%02d-%d")
    species.update(_outcrop_species(section, source=source))
    # Short-name arrays that take a fixed prefix. "const TCHAR* AssetIds[] =" occurs
    # twice -- the desert groundcover array, and again inside AddDesertUnderstoryBindings
    # -- so the second read is scoped to that helper's body. (scope, marker, prefix, lower).
    understory = _after(section, "bool AddDesertUnderstoryBindings", source=source)
    for scope, marker, prefix, lower in (
          (section, "const TCHAR* SnowAssetIds[] =", "species/", False),
          (section, "const TCHAR* HoltburgAssetIds[] =", "species/", False),
        (section, "const TCHAR* Names[] =", "species/herb-", True),
        (section, "const TCHAR* AssetIds[] =", "species/", False),
        (section, "const TCHAR* BroadAssetIds[] =", "species/", False),
        (understory, "const TCHAR* AssetIds[] =", "species/", False),
    ):
        for name in _TEXT_NAME.findall(_array(scope, marker, source=source)):
            species.add(prefix + (name.lower() if lower else name))
    # Volcanic relief: every slug is a fracture species; the first four are also walls.
    slugs = _TEXT_NAME.findall(_array(
        _after(section, "bool AddVolcanicReliefBindings", source=source),
        "const TCHAR* Slugs[] =", source=source))
    species.update("species/volcanic-fracture-" + name for name in slugs)
    species.update("species/volcanic-wall-" + name for name in slugs[:4])
    return species


def parse_provider_species(text, *, source):
    """Species keys the MattekarRendition provider plan declares (the runtime mirror)."""
    marker = ("TArray<FString> MicroSpecies" if "TArray<FString> MicroSpecies" in text
              else "const FString MicroSpecies[]")
    section = _between(text, marker, "auto AddSpecies =", source=source)
    species = {"species/" + slug for slug in _TEXT_NAME.findall(section)}
    species.update(_outcrop_species(text, source=source))
    # The botanical understory loops over a brace list whose first name sits in the marker.
    loop = _array(text, 'for (const TCHAR* Name : {TEXT("Yarrow")', source=source, closer="})")
    species.update("species/herb-" + name.lower()
                   for name in ("Yarrow", *_TEXT_NAME.findall(loop)))
    return species


class BiomeProviderCatalogTests(unittest.TestCase):
    def test_generated_outcrop_species_mirror_reads_loop_bounds(self):
        fixture = '''for (int32 Formation = 0; Formation < 2; ++Formation)
        for (int32 Ledge = 0; Ledge < 1; ++Ledge)
        TEXT("volcanic-wall-outcrop-%02d-%d")'''
        self.assertEqual(_outcrop_species(fixture, source='fixture'), {
            'species/volcanic-wall-outcrop-00-0', 'species/volcanic-wall-outcrop-01-0'})
        with self.assertRaises(_MirrorParseError):
            _outcrop_species(fixture.replace('Formation < 2', 'Formation < Count'), source='fixture')

    def test_base_catalog_has_classic_none_and_dedicated_remastered_authored_art(self):
        records, bundles = p2_catalog.build_specs()
        built = catalog.build_catalog(records, bundles)
        self.assertEqual(77, built.record_count)
        self.assertEqual(2, built.bundle_count)
        remastered = next(
            bundle for bundle in bundles
            if bundle.rendition == catalog.Rendition.REMASTERED)
        self.assertEqual(76, len(remastered.members))
        self.assertEqual({
            "BiomeTerrainOutcropA9B4MeshV1",
            "BiomeRemasteredProfileV1", "BiomeMicroMeshV1", "BiomeVolcanicReliefMaterialV1",
            "BiomeMicroMaterialV1", "BiomeMesoMeshV1", "BiomeMesoMaterialV1",
            "BiomeDesertMicroMeshV1", "BiomeDesertMesoMeshV1",
            "BiomeDesertShrubMeshV1", "BiomeDesertSandstoneMeshV1",
            "BiomeDesertStoryMeshV1",
            "BiomeMicroMeshVariantV1", "BiomeMesoMeshVariantV1",
            "BiomePcgShortGrassMeshV1",
            "BiomeSpreadingGrassMeshV1", "BiomeBentGrassMeshV1",
            "BiomeForestTallFernMeshV1", "BiomeForestMossRockMeshV1",
            "BiomeForestMushroomsMeshV1", "BiomeForestFallenTwigsMeshV1",
            "BiomeDenseGrassMeshV1", "BiomeStoneMaterialV1", "BiomeTundraStoneMaterialV1", "BiomeBarkMaterialV1",
            "BiomeHerbYarrowMeshV1", "BiomeHerbComfreyMeshV1", "BiomeHerbMugwortMeshV1",
            "BiomeHerbGinsengMeshV1", "BiomeHerbShadowrootMeshV1", "BiomeHerbSoulweedMeshV1",
            "BiomeHerbDamianaMeshV1", "BiomeHerbMyrrhMeshV1",
            "BiomeDesertSaltbushMeshV1", "BiomeDesertSpearRosetteMeshV1",
            "BiomeDesertWildflowersMeshV1", "BiomeDesertCurledLeafLitterMeshV1",
            "BiomeDesertRootFragmentsMeshV1", "BiomeDesertIronstoneChipsMeshV1",
            "BiomeDesertWindGrassMeshV1", "BiomeDesertMineralFragmentsMeshV1",
            "BiomeDesertSpreadingGrassMeshV1", "BiomeDesertSeedheadGrassMeshV1", "BiomeHerbWormwoodMeshV1", "BiomeDesertPalmFrondLitterMeshV1", "BiomeDesertWeatheredSlabMeshV1", "BiomeDesertQuartzClusterMeshV1", "BiomeDesertDeadScrubMeshV1",
          } | {"Biome"+name+"MeshV1" for _,name in
               (*p2_catalog.HOLTBURG_COVER_ASSETS,*p2_catalog.SNOW_CORNER_ASSETS,*p2_catalog.SNOW_FOLLOWON_ASSETS,*p2_catalog.VOLCANIC_RELIEF_ASSETS,*p2_catalog.VOLCANIC_WALL_ASSETS)}, {
            record.provides_contract for record in records
            if record.bundle_key == remastered.key
        })
        self.assertEqual(
            catalog.Rendition.REMASTERED,
            remastered.compatibility[0].effective[
                int(catalog.PresentationFamily.ENVIRONMENT)],
        )

    def test_remastered_meshes_fit_the_production_placement_limits(self):
        # The fine placer sizes its cells, desert surface support and authored height by the
        # production_v1 / p2_catalog limits: every promoted mesh must still fit them.
        biome_root = ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "Biome"
        expected = (
            ("R3/HoltburgGroundCover", "holtburg-dry-grass.mesh.json", "species/holtburg-dry-grass"),
            ("R3/HoltburgGroundCover", "holtburg-creeping-weed.mesh.json", "species/holtburg-creeping-weed"),
            ("R3/HoltburgGroundCover", "holtburg-fine-grass.mesh.json", "species/holtburg-fine-grass"),
            # Lawn clumps draw a region's share of the meadow grass tufts; meshes, not species.
            ("R3/HoltburgGroundCover", "holtburg-lawn-clump-a.mesh.json", None),
            ("R3/HoltburgGroundCover", "holtburg-lawn-clump-b.mesh.json", None),
            ("R3/HoltburgGroundCover", "holtburg-lawn-clump-c.mesh.json", None),
            ("R3/HoltburgGroundCover", "holtburg-white-flowers.mesh.json", "species/holtburg-white-flowers"),
            ("R3/HoltburgGroundCover", "holtburg-hillside-scrub.mesh.json", "species/holtburg-hillside-scrub"),

            ("R2B", "forest-micro-composite.mesh.json", "species/grass-blade"),
            ("R2B", "forest-micro-composite-b.mesh.json", "species/grass-blade-b"),
            ("R2B", "forest-short-grass.mesh.json", "species/short-grass"),
            ("R2B/Groundcover", "forest-spreading-grass.mesh.json",
             "species/short-grass-spreading"),
            ("R2B/Groundcover", "forest-bent-grass.mesh.json",
             "species/short-grass-bent"),
            ("R3/Desert", "desert-micro-composite.mesh.json",
             "species/desert-pebble"),
            ("R3/Desert", "desert-dry-tuft-clump.mesh.json", "species/dry-tuft"),
            ("R3/Desert", "desert-dry-shrub-cluster.mesh.json",
             "species/desert-shrub"),
            ("R3/Desert", "desert-sandstone-shards.mesh.json",
             "species/sandstone-shard"),
            ("R3/Desert", "desert-story-scatter.mesh.json",
             "species/desert-story-scatter"),
        )
        for relative_root, name, species in expected:
            self.assert_fits_fine_placement(biome_root / relative_root / name, species)

    @requires_authored_art
    def test_fern_clumps_fit_the_production_placement_limits(self):
        # The fern clumps are World Art on the forest fern's construction (#4298 follow-up),
        # which the public mirror omits; they draw species/fern-clump and fern-clump-b.
        world_art = ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "WorldArt" / "ForestFernClump"
        for name, species in (("forest-fern-clump-v2.mesh.json", "species/fern-clump"),
                              ("forest-fern-clump-b-v2.mesh.json", "species/fern-clump-b")):
            self.assert_fits_fine_placement(world_art / name, species)

    def assert_fits_fine_placement(self, path, species):
        with self.subTest(mesh=path.name):
            payload = json.loads(path.read_text(encoding="ascii"))
            actual_min = [min(row[index] for row in payload["vertices"])
                          for index in range(3)]
            actual_max = [max(row[index] for row in payload["vertices"])
                          for index in range(3)]
            radius = max(math.hypot(row[0], row[1]) for row in payload["vertices"])
            slope_policy = production_v1.DESERT_SLOPE_POLICIES.get(species)
            if slope_policy and slope_policy[0] == "surface":
                support_radius_cm, maximum_gap_cm = (
                    production_v1.DESERT_SURFACE_SUPPORT_POLICIES[species])
                self.assertGreaterEqual(support_radius_cm, math.ceil(radius * 100.0))
                self.assertGreater(maximum_gap_cm, 0)
                vertical_radius = max(abs(actual_min[2]), abs(actual_max[2]))
                radius = math.hypot(radius, vertical_radius)
            self.assertLessEqual(
                radius * production_v1.REMASTERED_FINE_MAX_SCALE,
                (production_v1.GRID_SIDE * production_v1.CELL_CENTIMETERS
                 / production_v1.REMASTERED_FINE_MICRO_GRID_SIDE) / 200.0,
            )
            self.assertLessEqual(
                actual_max[2], p2_catalog.MAXIMUM_AUTHORED_FINE_HEIGHT_METERS,
            )

    def test_project_authored_record_identity_tracks_runtime_lineage_not_payload(self):
        records, _ = p2_catalog.build_specs()
        record = next(
            row for row in records
            if row.provides_contract == "BiomeTundraRibbonGrassMeshV1")
        payload = (ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "Biome" /
                   "R3" / "SnowTundra" / "tundra-ribbon-grass.mesh.json").read_bytes()
        self.assertNotEqual(hashlib.sha256(payload).digest(), record.source_hash)
        self.assertNotEqual(hashlib.sha256(payload).digest(), record.authoring_hash)

    def test_ue_authored_species_sets_match_the_production_profiles(self):
        profiles = json.loads(
            (ROOT / "tools/biome/data/profiles_v1.json").read_text(encoding="ascii"))
        expected = {
            row[field]
            for row in profiles["profiles"]
            for field in ("micro_species", "meso_species")
        }
        expected.update(
            species for _threshold, species
            in production_v1.REMASTERED_FINE_DESERT_MICRO_VARIANTS
        )
        expected.update(production_v1.REMASTERED_FINE_FOREST_VARIANT_BY_BASE_SPECIES.values())
        expected.add(p2_catalog.SHORT_GRASS_SPECIES_KEY)
        expected.update(("species/short-grass-spreading", "species/short-grass-bent", "species/short-grass-dense"))
        expected.update(corner_accents.SPECIES)
        expected.update(desert_corner.SPECIES)
        expected.update(production_v1.snow_corner.SPECIES)
        expected.update(production_v1.holtburg.SPECIES)
        expected.update(production_v1.holtburg.AUTHORED_SPECIES)
        expected.update(production_v1.holtburg_outcrops.SPECIES)
        expected.update(production_v1.volcanic_corner.SPECIES)
        expected.update(production_v1.volcanic_wall.SPECIES)

        commandlet = (ROOT / (
            "ue/Plugins/AcBridge/Source/AcBridgeCommandlets/Private/"
            "AcBiomeP2ProfileGen.cpp")).read_text(encoding="ascii")
        provider_dir = ROOT / "ue/Plugins/AcBridge/Source/MattekarRendition/Private"
        provider = "".join(
            (provider_dir / name).read_text(encoding="ascii") for name in (
                "MattekarRenditionProviderPlan.cpp",
                "MattekarRenditionProviderPlanEnvironment.cpp",
                "MattekarRenditionProviderPlanContent.cpp",
            )
        )
        self.assertEqual(
            expected, parse_commandlet_species(commandlet, source="AcBiomeP2ProfileGen.cpp") |
            set(_SPECIES_LITERAL.findall((ROOT / "ue/Plugins/AcBridge/Source/AcBridgeCommandlets/Private/AcHoltburgHillBindings.h").read_text(encoding="ascii"))))
        self.assertEqual(
            expected, parse_provider_species(provider, source="MattekarRenditionProviderPlan*.cpp"))


    def test_bindings_build_one_restored_bundle_of_runtime_setups(self):
        binding_bytes = _REVIEWED_BINDINGS.read_bytes()
        records, bundles = provider_catalog_v1.build_specs(binding_bytes)
        catalog.build_catalog(records, bundles)
        self.assertEqual(len(records), len(json.loads(binding_bytes)["records"]) + 1)
        self.assertEqual(len(bundles), 1)
        self.assertEqual(bundles[0].rendition, catalog.Rendition.RESTORED)
        self.assertEqual(bundles[0].family_mask, 1 << int(catalog.PresentationFamily.ENVIRONMENT))
        self.assertTrue(all(
            row.family == catalog.PresentationFamily.ENVIRONMENT
            and row.rendition == catalog.Rendition.RESTORED
            and row.provenance == catalog.ProvenanceKind.DERIVED_DAT
            and row.provides_contract_revision == 2
            and row.paths[0].startswith("/Game/AcAssets/") for row in records))
        # Each species carries its retail Setup as the payload key: the runtime builds that
        # Setup from the Local bound-mesh corpus.
        expected = {row["species_key"].removeprefix("species/"): int(row["setup_did"], 16)
                    for row in json.loads(binding_bytes)["records"]}
        species = {row.target_key.identity.value.removeprefix("biome-species-"): row.payload_key
                   for row in records if row.provides_contract == "BiomeSpeciesMeshV1"}
        self.assertEqual(set(species), set(expected))
        for slug, key in species.items():
            self.assertEqual((key.namespace, key.kind, key.identity.value),
                             (catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP, expected[slug]))
        self.assertEqual(
            sum(row.provides_contract == "BiomePlacementSetV1" for row in records), 1)
        self.assertLessEqual({row.target_key for row in records}, {
            target for target, _family, _rendition
            in provider_catalog_v1.production_authority_targets()})

        reordered = json.loads(binding_bytes)
        reordered["records"].reverse()
        reordered_records, _ = provider_catalog_v1.build_specs(json.dumps(reordered).encode())
        self.assertEqual({(row.target_key, row.payload_key) for row in reordered_records},
                         {(row.target_key, row.payload_key) for row in records})

    def test_invalid_bindings_fail_closed(self):
        valid = json.loads(_REVIEWED_BINDINGS.read_bytes())

        def mutated(change):
            document = json.loads(json.dumps(valid))
            change(document)
            return json.dumps(document).encode()

        cases = {
            "not a Setup": lambda doc: doc["records"][0].update(setup_did="0x010005BA"),
            "not canonical": lambda doc: doc["records"][0].update(setup_did="0x20005ba"),
            "shared Setup": lambda doc: doc["records"][1].update(
                setup_did=doc["records"][0]["setup_did"]),
            "unknown species": lambda doc: doc["records"][0].update(
                species_key="species/unreviewed"),
            "missing species": lambda doc: doc["records"].pop(),
            "missing omission": lambda doc: doc["omitted_species"].pop(),
            "bound and omitted": lambda doc: doc["omitted_species"].append(
                doc["records"][0]["species_key"]),
            "duplicate omission": lambda doc: doc["omitted_species"].append(
                doc["omitted_species"][0]),
            "invalid omissions": lambda doc: doc.update(omitted_species="species/dry-tuft"),
            "schema": lambda doc: doc.update(schema="other"),
        }
        for label, change in cases.items():
            with self.subTest(label), self.assertRaises(
                    provider_catalog_v1.BiomeProviderCatalogError):
                provider_catalog_v1.build_specs(mutated(change))
        with tempfile.TemporaryDirectory() as temporary, self.assertRaisesRegex(
                provider_catalog_v1.BiomeProviderCatalogError, "unavailable"):
            provider_catalog_v1.family_specs(Path(temporary))

    def test_explicit_omission_replaces_a_mesh_without_changing_base_authority(self):
        bindings = json.loads(_REVIEWED_BINDINGS.read_bytes())
        removed = bindings["records"].pop()
        bindings["omitted_species"].append(removed["species_key"])
        records, bundles = provider_catalog_v1.build_specs(json.dumps(bindings).encode())
        catalog.build_catalog(records, bundles)
        self.assertEqual(len(records), len(bindings["records"]) + 1)
        self.assertFalse(any(row.payload_key == provider_catalog_v1._setup_key(
            int(removed["setup_did"], 16)) for row in records))


if __name__ == "__main__":
    unittest.main()
