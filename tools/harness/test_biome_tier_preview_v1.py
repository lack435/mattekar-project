"""tools.biome.tier_preview_v1: a recipe preview swaps only the named chunks and leaves the marker."""
from pathlib import Path
import tempfile
import types
import unittest
from unittest import mock

from tools.biome import tier_preview_v1 as preview


class TierPreviewTests(unittest.TestCase):
    def test_swaps_the_chunks_holding_the_words_and_keeps_the_marker(self):
        world = preview.TIERS["family"]
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary)
            directory = world.tier.project_cache_directory(repo)
            directory.mkdir(parents=True)
            marker = directory / world.tier.VERSION_MARKER_NAME
            marker.write_text("stale on purpose\n", encoding="ascii")
            holtburg = directory / world.tier.chunk_file_name(0x99AA, 17)
            elsewhere = directory / world.tier.chunk_file_name(0x0000, 17)
            for chunk in (holtburg, elsewhere):
                chunk.write_bytes(b"old")

            def build(_inputs, output, *, origin_word, side, workers, write_report):
                output.mkdir(parents=True, exist_ok=True)
                (output / world.artifact_name).write_bytes(f"new {origin_word:04X} {side}".encode("ascii"))

            with mock.patch.object(world.tier, "read_version_marker", return_value=types.SimpleNamespace(chunk_side=17)), \
                    mock.patch.object(preview.ground_fields, "build_tier"), \
                    mock.patch.object(preview.compact, "Inputs"), \
                    mock.patch.object(world.producer, "_build_region", side_effect=build):
                report = preview.preview("family", [0xA9B4, 0xA9B3], repo=repo)

            # A9B4 and A9B3 share one 17x17 chunk; nothing else is touched.
            self.assertEqual(report["previewed_chunks"], ["0x99AA"])
            self.assertEqual(holtburg.read_bytes(), b"new 99AA 17")
            self.assertEqual(elsewhere.read_bytes(), b"old")
            self.assertEqual(marker.read_text(encoding="ascii"), "stale on purpose\n")
            self.assertFalse(any(path.name.endswith(".preview.tmp") for path in directory.parent.iterdir()))


if __name__ == "__main__":
    unittest.main()
