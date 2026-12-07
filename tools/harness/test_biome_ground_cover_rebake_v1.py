"""ADR 0049 authoring loop: a region edit re-bakes only the world-tier chunks it changes."""
import json
from pathlib import Path
import tempfile
import types
import unittest
from unittest import mock

from tools.biome import compact_coverage_v1 as compact
from tools.biome import family_dressing_v1 as dressing
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import ground_cover_rebake_v1 as rebake
from tools.biome import ground_cover_regions_v1 as regions
from tools.harness.test_biome_ground_cover_fields_v1 import layer, region_document
from tools.rendition import biome_coverage_tier_v1 as coverage_tier
from tools.rendition import biome_family_dressing_tier_v1 as family_tier
from tools.rendition import biome_ground_fields_tier_v1 as fields_tier


def write_regions(directory: Path, *documents) -> Path:
    directory.mkdir(parents=True, exist_ok=True)
    for path in directory.glob("*.json"):
        path.unlink()
    for document in documents:
        (directory / f"{document['id']}.json").write_text(json.dumps(document), encoding="ascii")
    return directory


def fields_of(*documents) -> ground_fields.Fields:
    return ground_fields.Fields(ground_fields.to_bytes(ground_fields.rasterize(
        [regions.parse_region(document) for document in documents])))


# A density region over Holtburg's west edge: A8B4 and A9B4 both fall in chunk 0x99AA.
DENSITY = region_document("west-edge", layers=[layer(channel="coverage.density", value=0.5)])
SHAPE = region_document("west-edge", layers=[layer(channel="coverage.height", op="set", value=0.5)])


class PlanningTests(unittest.TestCase):
    def test_only_the_steered_channels_and_their_chunks_change(self):
        empty, steered = fields_of(), fields_of(DENSITY)
        self.assertEqual(rebake.changed_blocks(empty, steered, compact.FIELD_CHANNELS), {0xA8B4, 0xA9B4})
        self.assertEqual(rebake.changed_blocks(empty, steered, dressing.FIELD_CHANNELS), set())
        # A runtime-only edit changes no bake channel at all.
        self.assertEqual(rebake.changed_blocks(empty, fields_of(SHAPE), compact.FIELD_CHANNELS), set())
        self.assertEqual(rebake.chunk_origins({0xA8B4, 0xA9B4}, 17), (0x99AA,))
        self.assertEqual(rebake.chunk_origins({0x0000, 0x1110, 0xFEFE}, 17), (0x0000, 0x1100, 0xEEEE))


class RebakeTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.repo = Path(temporary.name)
        self.regions = self.repo / "regions"
        # Hermetic: the tiers start baked against no regions, whatever the checkout ships.
        patcher = mock.patch.object(regions, "REGION_DIRECTORY", self.regions)
        patcher.start()
        self.addCleanup(patcher.stop)
        for tier, producer in ((coverage_tier, compact), (family_tier, dressing)):
            directory = tier.project_cache_directory(self.repo)
            directory.mkdir(parents=True)
            (directory / tier.chunk_file_name(0x99AA, 17)).write_bytes(b"old")
            (directory / tier.chunk_file_name(0x0000, 17)).write_bytes(b"old")
            tier.write_version_marker(directory, tier.source_versions(self.repo))
        self.built = []

    def fake_region(self, producer):
        name = rebake.WORLD_TIERS[0 if producer is compact else 1].artifact_name

        def build(inputs, output, *, origin_word, side, workers, write_report):
            self.built.append((producer.__name__, origin_word, side))
            Path(output).mkdir(parents=True, exist_ok=True)
            (Path(output) / name).write_bytes(b"new %04x" % origin_word)
        return build

    def run_rebake(self, *documents):
        write_regions(self.regions, *documents)
        with mock.patch.object(compact, "Inputs", lambda *args: types.SimpleNamespace()), \
                mock.patch.object(compact, "_build_region", self.fake_region(compact)), \
                mock.patch.object(dressing, "_build_region", self.fake_region(dressing)):
            return rebake.rebake(region_directory=self.regions, repo=self.repo)

    def test_a_density_edit_rebakes_only_its_chunk_and_binds_the_new_fields(self):
        report = self.run_rebake(DENSITY)
        self.assertEqual(self.built, [("tools.biome.compact_coverage_v1", 0x99AA, 17)])
        self.assertEqual(report["rebaked_chunks"], {coverage_tier.DIRECTORY_NAME: ["0x99AA"]})
        coverage = coverage_tier.project_cache_directory(self.repo)
        self.assertEqual((coverage / coverage_tier.chunk_file_name(0x99AA, 17)).read_bytes(), b"new 99aa")
        self.assertEqual((coverage / coverage_tier.chunk_file_name(0x0000, 17)).read_bytes(), b"old")
        steered = fields_of(DENSITY)
        self.assertEqual(coverage_tier.read_version_marker(coverage).fields_tag,
                         steered.tag(compact.FIELD_CHANNELS))
        family = family_tier.project_cache_directory(self.repo)
        self.assertEqual((family / family_tier.chunk_file_name(0x99AA, 17)).read_bytes(), b"old")
        self.assertEqual(family_tier.read_version_marker(family).fields_tag, 0)
        # The shipped fields now match the regions, so the next edit diffs against them...
        self.assertEqual(rebake.baseline(fields_tier.project_cache_directory(self.repo)).data, steered.data)
        # ...and removing the region restores the chunk from the baseline it left.
        self.built.clear()
        self.run_rebake()
        self.assertEqual(self.built, [("tools.biome.compact_coverage_v1", 0x99AA, 17)])
        self.assertEqual(coverage_tier.read_version_marker(coverage).fields_tag, 0)

    def test_a_runtime_channel_edit_rebakes_nothing(self):
        report = self.run_rebake(SHAPE)
        self.assertEqual((self.built, report["rebaked_chunks"]), ([], {}))
        self.assertEqual(rebake.baseline(fields_tier.project_cache_directory(self.repo)).data,
                         fields_of(SHAPE).data)

    def test_a_failure_before_any_chunk_is_replaced_keeps_the_tier_current(self):
        write_regions(self.regions, DENSITY)
        coverage = coverage_tier.project_cache_directory(self.repo)
        before = coverage_tier.read_version_marker(coverage)
        with mock.patch.object(compact, "Inputs", lambda *args: types.SimpleNamespace()), \
                mock.patch.object(compact, "_build_region", side_effect=OSError("held open")):
            with self.assertRaises(OSError):
                rebake.rebake(region_directory=self.regions, repo=self.repo)
        self.assertEqual(coverage_tier.read_version_marker(coverage), before)
        # Interrupted once a swap has begun: the tier stays unmarked for the full bake.
        with mock.patch.object(compact, "Inputs", lambda *args: types.SimpleNamespace()), \
                mock.patch.object(compact, "_build_region", self.fake_region(compact)), \
                mock.patch.object(rebake, "_swap_in", side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):
                rebake.rebake(region_directory=self.regions, repo=self.repo)
        self.assertFalse((coverage / coverage_tier.VERSION_MARKER_NAME).exists())

    def test_a_tier_the_baseline_did_not_bake_needs_the_full_bake(self):
        coverage = coverage_tier.project_cache_directory(self.repo)
        stale = coverage_tier.source_versions(self.repo)
        coverage_tier.write_version_marker(coverage, coverage_tier.VersionMarker(
            stale.format_version, stale.recipe_revision + 1, stale.chunk_side))
        with self.assertRaisesRegex(rebake.RebakeError, "full tier bake"):
            self.run_rebake(DENSITY)
        coverage_tier.write_version_marker(coverage, coverage_tier.VersionMarker(
            stale.format_version, stale.recipe_revision, stale.chunk_side, 12345, stale.towns_tag))
        with self.assertRaisesRegex(rebake.RebakeError, "not baked against"):
            self.run_rebake(DENSITY)
        # A tier baked against another world town index needs the full bake too.
        coverage_tier.write_version_marker(coverage, coverage_tier.VersionMarker(
            stale.format_version, stale.recipe_revision, stale.chunk_side, 0, stale.towns_tag ^ 1))
        with self.assertRaisesRegex(rebake.RebakeError, "full tier bake"):
            self.run_rebake(DENSITY)
        self.assertEqual(self.built, [])


if __name__ == "__main__":
    unittest.main()
