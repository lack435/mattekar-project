"""Shipped biome family dressing tier (issue #1295): the ACBK sibling of the coverage tier,
bound and validated as a third Base tier beside the meshrep cache and compact coverage."""

import os
import tempfile
import types
import unittest
from pathlib import Path

from tools.biome import family_dressing_v1 as dressing
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import town_index_v1 as town_index
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import biome_coverage_tier_v1 as coverage
from tools.rendition import biome_family_dressing_tier_v1 as tier
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import production_pack_v1 as production
from tools.harness.test_rendition_biome_coverage_tier_v1 import make_tier as make_coverage_tier
from tools.harness.test_rendition_meshrep_cache_v1 import make_base
from tools.harness.optional_inputs import requires_authored_art
from tools.harness.fixture_regions import fixture_regions

# Fixtures tile the world at side 85 (9 chunks); the shipped tier uses WORLD_CHUNK_SIDE.
MARKER = tier.VersionMarker(1, 12345, 85)
FIXTURE_ORIGINS = tier.world_chunk_origins(85)


def make_tier(directory: Path, origins=FIXTURE_ORIGINS, marker=MARKER, salt: bytes = b""):
    directory.mkdir(parents=True, exist_ok=True)
    for index, origin in enumerate(origins):
        (directory / tier.chunk_file_name(origin, marker.chunk_side)).write_bytes(
            b"ACBK" + salt + bytes([index]) * (16 + index))
    tier.write_version_marker(directory, marker)



def _counts(result):
    return result.copied, result.kept

class BiomeFamilyDressingTierTests(unittest.TestCase):
    def test_marker_names_the_family_tier_and_tags_the_producer_recipe(self):
        self.enterContext(fixture_regions())
        parsed = tier.parse_version_marker(tier.marker_text(MARKER).encode("ascii"))
        self.assertEqual(parsed, MARKER)
        versions = tier.source_versions()
        self.assertEqual(versions.format_version, dressing.VERSION)
        self.assertEqual(versions.chunk_side, tier.WORLD_CHUNK_SIDE)
        self.assertEqual(versions.recipe_revision, int.from_bytes(dressing.recipe_hash()[:4], "big"))
        self.assertLess(versions.recipe_revision, 10 ** 10)  # fits the marker's digit bound
        # A coverage marker is not a family marker and vice versa.
        with self.assertRaises(tier.BiomeFamilyDressingTierError):
            tier.parse_version_marker(coverage.marker_text(coverage.VersionMarker(3, 24, 17)).encode("ascii"))
        with self.assertRaises(coverage.BiomeCoverageTierError):
            coverage.parse_version_marker(tier.marker_text(MARKER).encode("ascii"))

    def test_chunk_names_are_the_acbk_family_and_do_not_mix_with_coverage(self):
        self.assertEqual(tier.chunk_file_name(0xA0A0, 17), "acbk_a0a0_17.acbk")
        self.assertEqual(tier.parse_chunk_file_name("acbk_a0a0_17.acbk"), (0xA0A0, 17))
        for name in ("acbc_a0a0_17.acbc", "acbk_A0A0_17.acbk", "acbk_a0a0_017.acbk", "x.acbk"):
            self.assertIsNone(tier.parse_chunk_file_name(name), name)
        self.assertNotEqual(tier.DIRECTORY_NAME, coverage.DIRECTORY_NAME)
        self.assertNotEqual(tier.SIDECAR_NAME, coverage.SIDECAR_NAME)
        self.assertNotEqual(tier.VERSION_MARKER_NAME, coverage.VERSION_MARKER_NAME)

    def test_index_binds_only_a_complete_world_and_validates_bytes(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary) / tier.DIRECTORY_NAME
            make_tier(directory)
            index = tier.build_index(directory)
            self.assertEqual(index.versions, MARKER)
            self.assertEqual(index.value["schema"], tier.SCHEMA)
            self.assertEqual(index.value["directory"], tier.DIRECTORY_NAME)
            parsed = tier.parse(index.canonical_json())
            self.assertEqual(parsed.entries, index.entries)
            tier.validate_directory(directory, parsed)
            with self.assertRaises(coverage.BiomeCoverageTierError):
                coverage.parse(index.canonical_json())  # the coverage module refuses a family index
            (directory / "acbc_0000_85.acbc").write_bytes(b"coverage chunk in the wrong tier")
            with self.assertRaisesRegex(tier.BiomeFamilyDressingTierError, "foreign"):
                tier.build_index(directory)
            (directory / "acbc_0000_85.acbc").unlink()
            (directory / tier.chunk_file_name(0x5555, 85)).unlink()
            with self.assertRaisesRegex(tier.BiomeFamilyDressingTierError, "cover the world"):
                tier.build_index(directory)

    def test_stage_refuses_a_stale_marker_and_stages_a_current_tier(self):
        self.enterContext(fixture_regions())
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            real = tier.source_versions()
            make_tier(tier.project_cache_directory(repo), marker=tier.VersionMarker(
                real.format_version, real.recipe_revision + 1, real.chunk_side))
            with self.assertRaisesRegex(tier.BiomeFamilyDressingTierError, "Re-run the tier bake"):
                tier.stage(repo, root / "content")
            import shutil
            shutil.rmtree(tier.project_cache_directory(repo))
            make_tier(tier.project_cache_directory(repo),
                      origins=tier.world_chunk_origins(real.chunk_side), marker=real)
            staged = tier.stage(repo, root / "content")
            self.assertEqual(staged.copied, 226)
            self.assertTrue(tier.staging_directory(root / "content").is_dir())

    def test_build_tier_writes_one_chunk_per_origin_and_a_marker_for_the_side_it_cut(self):
        self.enterContext(fixture_regions())
        from unittest import mock

        pools = []

        def fake_region(inputs, output, *, origin_word, side, workers, write_report, pool, tier_chunk):
            pools.append(pool[0])
            Path(output).mkdir(parents=True, exist_ok=True)
            (Path(output) / "biome_family_dressing.acbk").write_bytes(b"ACBK" + origin_word.to_bytes(2, "big"))
            return {"accepted_placements": 1, "accepted_by_kit": {"kit/temperate-fine-base": 1},
                    "raw_bytes": 6, "zlib_6_bytes": 6, "footprint_failed_blocks": []}

        with tempfile.TemporaryDirectory() as temporary:
            tier_dir = Path(temporary) / tier.DIRECTORY_NAME
            no_regions = ground_fields.Fields(ground_fields.to_bytes(ground_fields.rasterize([])))
            towns = town_index.load()
            # The pool starts no worker until a task is submitted, and the fake region submits none.
            fake_inputs = types.SimpleNamespace(
                fields=no_regions, town_index=towns, control_path=Path("c"), fields_bytes=b"",
                source=types.SimpleNamespace(blocks={}),
                control=types.SimpleNamespace(data=b"", entries={}))
            with mock.patch.object(dressing.compact, "Inputs", lambda *args: fake_inputs), \
                    mock.patch.object(dressing, "region_tasks", lambda inputs, targets: ([], frozenset())), \
                    mock.patch.object(dressing, "_build_region", fake_region):
                summary = dressing.build_tier(Path("s"), Path("f"), Path("c"), tier_dir, chunk_side=85)
            # Every chunk shares the one worker pool the tier bake started.
            self.assertEqual(len(pools), 9)
            self.assertEqual(len({id(executor) for executor in pools}), 1)
            self.assertEqual(summary["chunk_count"], 9)
            self.assertEqual(summary["accepted_placements"], 9)
            index = tier.build_index(tier_dir)  # complete world at side 85, marker agrees
            # The bake binds the town index it read, the tag the stage expects (#2620).
            self.assertEqual(index.versions, tier.VersionMarker(dressing.VERSION, tier.recipe_tag(), 85, 0, towns.tag()))
            self.assertEqual(index.versions.towns_tag, tier.source_versions().towns_tag)
            self.assertEqual(len(index.entries), 10)
            self.assertFalse((Path(temporary) / f".{tier.DIRECTORY_NAME}.bake.tmp").exists())

    @requires_authored_art
    def test_three_tiers_bind_side_by_side_and_the_family_tier_swaps_in(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            make_coverage_tier(coverage.installed_cache_directory(content_root))
            coverage_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            family = tier.installed_cache_directory(content_root)
            make_tier(family)
            with self.assertRaisesRegex(production.ProductionPackError, "not bound"):
                production.validate_installed_base_release(content_root)
            both_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(both_id, coverage_id)
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            names = [row.relative_name for row in manifest.loose]
            self.assertIn(tier.SIDECAR_NAME, names)
            self.assertIn(coverage.SIDECAR_NAME, names)
            self.assertEqual(production.validate_installed_base_release(content_root), both_id)
            (family / tier.chunk_file_name(0x0000, 85)).write_bytes(b"ACBK-changed")
            with self.assertRaisesRegex(production.ProductionPackError, "BiomeFamilyDressing"):
                production.validate_installed_base_release(content_root)
            # A staged family tier swaps in with the sidecars; the coverage tier is untouched.
            staging = tier.staging_directory(content_root)
            make_tier(staging, salt=b"new")
            new_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                biome_family_dressing_source=staging)
            self.assertNotEqual(new_id, both_id)
            self.assertFalse(staging.exists())
            self.assertTrue((family / tier.chunk_file_name(0x0000, 85)).read_bytes().startswith(b"ACBKnew"))
            self.assertEqual(production.validate_installed_base_release(content_root), new_id)
            self.assertTrue(coverage.installed_cache_directory(content_root).is_dir())
            # An absent staged source removes and unbinds the family tier only.
            none_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                biome_family_dressing_source=content_root / "Mattekar" / "Rendition" / ".nothing")
            self.assertFalse(family.exists())
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            names = [row.relative_name for row in manifest.loose]
            self.assertNotIn(tier.SIDECAR_NAME, names)
            self.assertIn(coverage.SIDECAR_NAME, names)
            self.assertEqual(production.validate_installed_base_release(content_root), none_id)

    def test_player_install_stages_the_family_tier_beside_coverage(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game = root / "game"
            install_root = root / "install"
            (game / "Mattekar" / "Content" / "Paks").mkdir(parents=True)
            (game / "Mattekar.exe").write_bytes(b"launcher")
            for name in production.BASE_CONTAINER_FILES:
                (game / "Mattekar" / "Content" / "Paks" / name).write_bytes(name.encode())
            game_content = game / "Mattekar" / "Content"
            make_coverage_tier(coverage.installed_cache_directory(game_content))
            make_tier(tier.installed_cache_directory(game_content))
            content_root = install_root / "Mattekar" / "Content"
            copied, kept = _counts(pack.install_base_game(game, install_root))
            self.assertEqual(copied, 1 + 3 + 10 + 10)  # launcher, trio, two tiers of nine chunks + marker
            self.assertEqual(kept, 0)
            staging = tier.staging_directory(content_root)
            self.assertEqual(sorted(os.listdir(staging)),
                             sorted(os.listdir(tier.installed_cache_directory(game_content))))
            self.assertFalse(tier.installed_cache_directory(content_root).exists())
            copied, kept = _counts(pack.install_base_game(game, install_root))
            self.assertEqual((copied, kept), (0, 24))


if __name__ == "__main__":
    unittest.main()
