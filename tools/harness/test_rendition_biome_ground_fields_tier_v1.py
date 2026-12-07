"""Shipped ground-cover field tier (ADR 0049): the ACBG raster as a fourth Base tier, one
chunk (`acbg_0000_255.acbg`) covering the whole world."""

import shutil
import tempfile
import unittest
from pathlib import Path

from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import ground_cover_regions_v1 as regions
from tools.harness.fixture_regions import fixture_regions, write_regions
from tools.harness.optional_inputs import requires_authored_art
from tools.harness.test_rendition_meshrep_cache_v1 import make_base
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import biome_family_dressing_tier_v1 as family
from tools.rendition import biome_ground_fields_tier_v1 as tier
from tools.rendition import production_pack_v1 as production

CHUNK = "acbg_0000_255.acbg"


class BiomeGroundFieldsTierTests(unittest.TestCase):
    def test_one_chunk_tiles_the_world(self):
        self.assertEqual(tier.WORLD_CHUNK_SIDE, 255)
        self.assertEqual(tier.world_chunk_origins(), (0x0000,))
        self.assertEqual(tier.chunk_file_name(0x0000, 255), CHUNK)
        self.assertEqual(tier.parse_chunk_file_name(CHUNK), (0x0000, 255))
        # The regional tiers keep their 17-block chunks.
        self.assertEqual(family.WORLD_CHUNK_SIDE, 17)
        self.assertEqual(len(family.world_chunk_origins()), 225)

    def test_build_tier_without_regions_writes_one_chunk_and_a_marker_with_no_fields(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary) / tier.DIRECTORY_NAME
            ground_fields.build_tier(directory, Path(temporary) / "no-regions")
            self.assertEqual(sorted(p.name for p in directory.iterdir()),
                             [CHUNK, tier.VERSION_MARKER_NAME])
            fields = ground_fields.Fields.read(directory / CHUNK)
            self.assertEqual(fields.blocks, {})
            index = tier.build_index(directory)
            self.assertEqual(index.versions, tier.VersionMarker(
                ground_fields.VERSION, ground_fields.RASTER_REVISION, 255))
            self.assertNotIn("fields=", (directory / tier.VERSION_MARKER_NAME).read_text("ascii"))
            self.assertNotIn("fields_tag", index.value)
            tier.validate_directory(directory, tier.parse(index.canonical_json()))

    def test_build_tier_with_regions_binds_their_fields_and_replaces_stale_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            region_directory = write_regions(root / "regions")
            directory = root / tier.DIRECTORY_NAME
            directory.mkdir()
            # A chunk cut at another side and an interrupted write are swept by the bake.
            (directory / "acbg_0000_85.acbg").write_bytes(b"stale")
            (directory / f".{CHUNK}.{'0' * 32}.tmp").write_bytes(b"partial")
            report = ground_fields.build_tier(directory, region_directory)
            self.assertEqual(report["regions"], ["lawn"])
            self.assertEqual(sorted(p.name for p in directory.iterdir()),
                             [CHUNK, tier.VERSION_MARKER_NAME])
            fields = ground_fields.Fields.read(directory / CHUNK)
            self.assertIn(0xA9B4, fields.blocks)
            self.assertEqual(fields.data, ground_fields.to_bytes(ground_fields.rasterize(
                regions.load_regions(region_directory))))
            tag = fields.tag(channel.name for channel in regions.CHANNELS)
            self.assertNotEqual(tag, 0)
            self.assertIn(f"fields={tag}\n",
                          (directory / tier.VERSION_MARKER_NAME).read_text("ascii"))
            index = tier.build_index(directory)
            self.assertEqual(index.versions.fields_tag, tag)
            self.assertEqual(index.value["fields_tag"], tag)
            self.assertEqual(len(index.entries), 2)
            # A foreign file is refused rather than deleted.
            (directory / "notes.txt").write_text("mine", encoding="ascii")
            with self.assertRaisesRegex(tier.BiomeGroundFieldsTierError, "foreign"):
                ground_fields.build_tier(directory, region_directory)

    def test_index_refuses_a_missing_chunk(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary) / tier.DIRECTORY_NAME
            ground_fields.build_tier(directory, Path(temporary) / "no-regions")
            (directory / CHUNK).unlink()
            with self.assertRaisesRegex(tier.BiomeGroundFieldsTierError, "cover the world"):
                tier.build_index(directory)

    def test_stage_refuses_a_tier_baked_against_other_regions(self):
        self.enterContext(fixture_regions())  # stands in for the checked-in regions
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            ground_fields.build_tier(tier.project_cache_directory(repo),
                                     write_regions(root / "regions", value=0.5))
            with self.assertRaisesRegex(tier.BiomeGroundFieldsTierError, "Re-run the tier bake"):
                tier.stage(repo, root / "content")
            shutil.rmtree(tier.project_cache_directory(repo))
            ground_fields.build_tier(tier.project_cache_directory(repo))  # the default regions
            staged = tier.stage(repo, root / "content")
            self.assertEqual(staged.copied, 2)
            self.assertTrue((tier.staging_directory(root / "content") / CHUNK).is_file())

    @requires_authored_art
    def test_base_identity_binds_the_tier(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            without_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            staging = tier.staging_directory(content_root)
            ground_fields.build_tier(staging, Path(temporary) / "no-regions")
            with_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                biome_ground_fields_source=staging)
            self.assertNotEqual(with_id, without_id)
            self.assertTrue((tier.installed_cache_directory(content_root) / CHUNK).is_file())
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            self.assertIn(tier.SIDECAR_NAME, [row.relative_name for row in manifest.loose])
            self.assertEqual(production.validate_installed_base_release(content_root), with_id)


if __name__ == "__main__":
    unittest.main()
