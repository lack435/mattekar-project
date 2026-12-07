"""Shipped biome coverage tier (issue #1295): naming, index binding, validation, mirroring,
staging guard, and the multi-tier Base publish it shares with the meshrep cache and the family
dressing tier (test_rendition_biome_family_dressing_tier_v1 covers the third tier)."""

import os
import tempfile
import unittest
from pathlib import Path

from tools.biome import compact_coverage_v1 as compact
from tools.biome import town_index_v1 as town_index
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import biome_coverage_tier_v1 as tier
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import meshrep_cache_v1 as meshrep_cache
from tools.rendition import production_pack_v1 as production
from tools.harness.test_rendition_meshrep_cache_v1 import make_base, make_cache
from tools.harness.optional_inputs import requires_authored_art
from tools.harness.fixture_regions import fixture_regions


# Fixtures tile the world at side 85 (3x3 = 9 chunks) so completeness is cheap to satisfy;
# the shipped tier uses WORLD_CHUNK_SIDE (17 -> 225 chunks).
MARKER = tier.VersionMarker(3, 24, 85)
FIXTURE_ORIGINS = tier.world_chunk_origins(85)


def make_tier(directory: Path, origins=FIXTURE_ORIGINS, marker: tier.VersionMarker = MARKER,
              salt: bytes = b""):
    """A fixture tier: chunk files named by region (contents are arbitrary bytes for binding
    tests; the runtime and compact producer tests cover the ACBC payload itself)."""
    directory.mkdir(parents=True, exist_ok=True)
    for index, origin in enumerate(origins):
        (directory / tier.chunk_file_name(origin, marker.chunk_side)).write_bytes(
            b"ACBC" + salt + bytes([index]) * (32 + index))
    tier.write_version_marker(directory, marker)



def _counts(result):
    return result.copied, result.kept

class BiomeCoverageTierTests(unittest.TestCase):
    def test_marker_round_trips_and_matches_the_producer(self):
        self.enterContext(fixture_regions())
        parsed = tier.parse_version_marker(tier.marker_text(MARKER).encode("ascii"))
        self.assertEqual(parsed, MARKER)
        # The producer's marker binds the default regions' coverage fields (ADR 0049) and
        # the world town index (#2620).
        tag = ground_fields.load().tag(compact.FIELD_CHANNELS)
        self.assertEqual(tier.source_versions(), tier.VersionMarker(
            3, compact.RECIPE_REVISION, tier.WORLD_CHUNK_SIDE, tag, town_index.load().tag()))
        for bad in (b"format=3\nrecipe=24\n", b"format=3\nrecipe=24\nchunk=17\ntier=props\n",
                    b"format=3\nrecipe=24\nchunk=0\ntier=compact-coverage\n"):
            with self.assertRaises(tier.BiomeCoverageTierError):
                tier.parse_version_marker(bad)

    def test_chunk_names_are_canonical_and_tile_the_world(self):
        self.assertEqual(tier.chunk_file_name(0xA0A0, 17), "acbc_a0a0_17.acbc")
        self.assertEqual(tier.parse_chunk_file_name("acbc_a0a0_17.acbc"), (0xA0A0, 17))
        for name in ("acbc_A0A0_17.acbc", "acbc_a0a0_017.acbc", "acbc_ff00_1.acbc",
                     "acbc_f000_16.acbc", "acbc_a0a0_17.ACBC", "x.acbc"):
            self.assertIsNone(tier.parse_chunk_file_name(name), name)
        origins = tier.world_chunk_origins(17)
        self.assertEqual(len(origins), 225)
        covered = set()
        for origin in origins:
            for x in range(17):
                for y in range(17):
                    covered.add(((origin >> 8) + x) << 8 | ((origin & 0xFF) + y))
        self.assertEqual(len(covered), 65025)
        with self.assertRaisesRegex(tier.BiomeCoverageTierError, "tile"):
            tier.world_chunk_origins(16)

    def test_index_round_trips_binds_and_rejects_overlap_or_misalignment(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary) / tier.DIRECTORY_NAME
            make_tier(directory)
            index = tier.build_index(directory)
            self.assertEqual(index.versions, MARKER)
            self.assertEqual(len(index.entries), 10)  # nine chunks + the marker
            parsed = tier.parse(index.canonical_json())
            self.assertEqual(parsed.entries, index.entries)
            tier.validate_directory(directory, parsed)
            victim = directory / index.entries[0].relative_name
            data = bytearray(victim.read_bytes())
            data[-1] ^= 0xFF
            victim.write_bytes(bytes(data))
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "digest mismatch"):
                tier.validate_directory(directory, parsed)
            # A misaligned chunk, a chunk of another side, a foreign file, and a missing
            # chunk all refuse: a tier binds only when it tiles the world exactly.
            (directory / tier.chunk_file_name(0x0100, 85)).write_bytes(b"misaligned")
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "aligned"):
                tier.build_index(directory)
            (directory / tier.chunk_file_name(0x0100, 85)).unlink()
            (directory / tier.chunk_file_name(0x2200, 5)).write_bytes(b"other side")
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "chunk side"):
                tier.build_index(directory)
            (directory / tier.chunk_file_name(0x2200, 5)).unlink()
            (directory / "notes.txt").write_text("x", encoding="ascii")
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "foreign"):
                tier.build_index(directory)
            (directory / "notes.txt").unlink()
            (directory / tier.chunk_file_name(0x5555, 85)).unlink()
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "cover the world"):
                tier.build_index(directory)
            # A marker-only directory is not a tier either.
            empty = Path(temporary) / "empty"
            empty.mkdir()
            tier.write_version_marker(empty, MARKER)
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "cover the world"):
                tier.build_index(empty)

    def test_mirror_and_stage_guard(self):
        self.enterContext(fixture_regions())
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "source"
            make_tier(source)
            destination = root / "dest"
            result = tier.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (10, 0, 0))
            self.assertEqual(sorted(os.listdir(destination)), sorted(os.listdir(source)))
            (destination / tier.chunk_file_name(0x2222, 17)).write_bytes(b"stale")
            result = tier.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (0, 10, 1))
            result = tier.mirror(root / "absent", destination)
            self.assertEqual(result.removed, 10)
            self.assertFalse(destination.exists())
            # stage() refuses a tier baked for another format/recipe/chunk side.
            repo = root / "repo"
            make_tier(tier.project_cache_directory(repo), marker=tier.VersionMarker(2, 24, 85))
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "Re-run the tier bake"):
                tier.stage(repo, root / "content")
            # The fixture's chunk side is not the producer's, so stage() refuses it too; a
            # tier that matches the producer stages. Build one at the producer's side.
            make_tier(tier.project_cache_directory(repo))
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "Re-run the tier bake"):
                tier.stage(repo, root / "content")
            import shutil
            shutil.rmtree(tier.project_cache_directory(repo))
            real = tier.source_versions()
            make_tier(tier.project_cache_directory(repo),
                      origins=tier.world_chunk_origins(real.chunk_side), marker=real)
            # A matching marker over a partial tier fails at the stage, not later in publish.
            (tier.project_cache_directory(repo) / tier.chunk_file_name(0x0000, real.chunk_side)).unlink()
            with self.assertRaisesRegex(tier.BiomeCoverageTierError, "cover the world"):
                tier.stage(repo, root / "content")
            make_tier(tier.project_cache_directory(repo),
                      origins=tier.world_chunk_origins(real.chunk_side), marker=real)
            staged = tier.stage(repo, root / "content")
            self.assertEqual(staged.copied, 226)
            # An interrupted marker write leaves no residue for the next bake to trip on.
            residue = tier.project_cache_directory(repo) / (
                f".{tier.VERSION_MARKER_NAME}.{'0' * 32}.tmp")
            residue.write_text("x", encoding="ascii")
            tier.sweep_temporaries(tier.project_cache_directory(repo))
            self.assertFalse(residue.exists())
            self.assertTrue(tier.staging_directory(root / "content").is_dir())

    @requires_authored_art
    def test_base_identity_binds_both_tiers_and_release_validation_checks_them(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            plain_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertEqual(production.validate_installed_base_release(content_root), plain_id)

            coverage = tier.installed_cache_directory(content_root)
            make_tier(coverage)
            with self.assertRaisesRegex(production.ProductionPackError, "not bound"):
                production.validate_installed_base_release(content_root)
            bound_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(bound_id, plain_id)
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            names = [row.relative_name for row in manifest.loose]
            self.assertIn(tier.SIDECAR_NAME, names)
            self.assertNotIn(meshrep_cache.SIDECAR_NAME, names)
            self.assertEqual(production.validate_installed_base_release(content_root), bound_id)

            # Both tiers bind side by side; each changes the identity independently.
            make_cache(meshrep_cache.installed_cache_directory(content_root))
            both_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(both_id, bound_id)
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            names = [row.relative_name for row in manifest.loose]
            self.assertIn(tier.SIDECAR_NAME, names)
            self.assertIn(meshrep_cache.SIDECAR_NAME, names)
            self.assertEqual(production.validate_installed_base_release(content_root), both_id)
            (coverage / tier.chunk_file_name(0x0000, 85)).write_bytes(b"ACBC-changed")
            with self.assertRaisesRegex(production.ProductionPackError, "BiomeCoverage"):
                production.validate_installed_base_release(content_root)
            rebound_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(rebound_id, both_id)
            self.assertEqual(production.validate_installed_base_release(content_root), rebound_id)

    @requires_authored_art
    def test_staged_tier_is_swapped_in_with_the_sidecars(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            live = tier.installed_cache_directory(content_root)
            make_tier(live, salt=b"old")
            old_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            staging = tier.staging_directory(content_root)
            make_tier(staging, salt=b"new")
            new_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                biome_coverage_source=staging)
            self.assertNotEqual(new_id, old_id)
            self.assertFalse(staging.exists())
            self.assertFalse((content_root / "Mattekar" / "Rendition"
                              / tier.PREVIOUS_DIRECTORY_NAME).exists())
            self.assertEqual(production.validate_installed_base_release(content_root), new_id)
            chunk = (live / tier.chunk_file_name(0x0000, 85)).read_bytes()
            self.assertTrue(chunk.startswith(b"ACBCnew"))
            # An absent staged source removes the live tier and unbinds it.
            missing = content_root / "Mattekar" / "Rendition" / ".nothing"
            none_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                biome_coverage_source=missing)
            self.assertFalse(live.exists())
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            self.assertNotIn(tier.SIDECAR_NAME, [row.relative_name for row in manifest.loose])
            self.assertEqual(production.validate_installed_base_release(content_root), none_id)

    def test_player_install_stages_the_tier_for_the_publish_swap(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game = root / "game"
            install_root = root / "install"
            (game / "Mattekar" / "Content" / "Paks").mkdir(parents=True)
            (game / "Mattekar.exe").write_bytes(b"launcher")
            for name in production.BASE_CONTAINER_FILES:
                (game / "Mattekar" / "Content" / "Paks" / name).write_bytes(name.encode())
            make_tier(tier.installed_cache_directory(game / "Mattekar" / "Content"))
            content_root = install_root / "Mattekar" / "Content"
            copied, kept = _counts(pack.install_base_game(game, install_root))
            self.assertEqual(copied, 1 + 3 + 10)  # launcher, trio, nine chunks + marker
            self.assertEqual(kept, 0)
            staging = tier.staging_directory(content_root)
            self.assertEqual(sorted(os.listdir(staging)),
                             sorted(os.listdir(tier.installed_cache_directory(
                                 game / "Mattekar" / "Content"))))
            self.assertFalse(tier.installed_cache_directory(content_root).exists())
            copied, kept = _counts(pack.install_base_game(game, install_root))
            self.assertEqual((copied, kept), (0, 14))

    def test_runtime_loose_files_no_longer_carry_compact_coverage(self):
        self.assertNotIn("payload/environment/biome/biome_compact_coverage.acbc",
                         production.RUNTIME_LOOSE_FILES)


if __name__ == "__main__":
    unittest.main()
