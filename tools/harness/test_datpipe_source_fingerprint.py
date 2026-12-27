"""The export cache's datpipe identity is its source, which the bundle records beside the
published datpipe: a .NET patch on the build machine re-runs nothing on an update."""

from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import cookless_export_cache_v1 as export_cache


class DatPipeSourceFingerprintTests(unittest.TestCase):
    def test_a_bundled_datpipe_is_keyed_by_its_source_not_its_bytes(self):
        """An update whose datpipe was republished on a newer .NET patch, from the same source,
        keeps every export step cached; a datpipe source change does not."""
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "src"
            (source / "Development").mkdir(parents=True)
            (source / "obj").mkdir()
            (source / "datpipe.csproj").write_text("<Project />\n")
            (source / "Program.cs").write_text("class Program {}\n")
            (source / "Development" / "Probe.cs").write_text("class Probe {}\n")
            (source / "obj" / "project.assets.json").write_text("{}")
            published = Path(tmp) / "bundle" / "datpipe.exe"
            published.parent.mkdir()
            sidecar = published.parent / pack.DATPIPE_SOURCE_FINGERPRINT_NAME

            def key(executable: bytes) -> str:
                published.write_bytes(executable)
                sidecar.write_text(pack.datpipe_source_fingerprint(source) + "\n", encoding="ascii")
                with mock.patch.object(pack, "DATPIPE_PUBLISHED", published):
                    return pack._datpipe_binary_fingerprint()

            first = key(b"datpipe on .NET 10.0.8")
            self.assertEqual(key(b"datpipe on .NET 10.0.9"), first)
            # Developer-only commands, build residue and line endings are not the player's datpipe.
            (source / "Development" / "Probe.cs").write_text("class Probe { int X; }\n")
            (source / "obj" / "project.assets.json").write_text('{"changed": true}')
            (source / "Program.cs").write_bytes(b"class Program {}\r\n")
            self.assertEqual(key(b"datpipe on .NET 10.0.9"), first)
            (source / "Program.cs").write_text("class Program { int X; }\n")
            changed = key(b"datpipe on .NET 10.0.9")
            self.assertNotEqual(changed, first)

            # A damaged sidecar, or loose payloads beside the apphost, fall back to the bytes.
            sidecar.write_text("not a fingerprint", encoding="ascii")
            with mock.patch.object(pack, "DATPIPE_PUBLISHED", published):
                self.assertNotIn(pack._datpipe_binary_fingerprint(), (first, changed))
            key(b"datpipe on .NET 10.0.9")
            # A bundled step-equivalence table beside datpipe.exe is NOT a loose .NET payload.
            (published.parent / "datpipe.step-equivalence.v1.json").write_text("{}\n", encoding="ascii")
            with mock.patch.object(pack, "DATPIPE_PUBLISHED", published):
                self.assertEqual(pack._datpipe_binary_fingerprint(), changed)
            published.with_suffix(".dll").write_bytes(b"payload")
            with mock.patch.object(pack, "DATPIPE_PUBLISHED", published):
                self.assertNotEqual(pack._datpipe_binary_fingerprint(), changed)

    def test_only_the_compared_retail_dats_keep_an_equal_earlier_export(self):
        """A datpipe whose retail output did not change exports every other world again, a modified
        DAT that keeps retail's iterations included; one nobody compared exports everything again."""
        with tempfile.TemporaryDirectory() as tmp:
            dats, overlay = Path(tmp) / "dats", Path(tmp) / "overlay"
            dats.mkdir()
            overlay.mkdir()
            for name in pack.REQUIRED_DATS:
                (dats / name).write_bytes(name.encode("ascii"))
            retail = pack._dat_content_fingerprint(dats)

            def key(source: str, patch: bytes | None = None) -> str:
                if patch is not None:
                    (overlay / "client_cell_1.ovl").write_bytes(pack.DAT_OVERLAY_HEADER + patch)
                with (mock.patch.object(pack, "DAT_OVERLAY", None if patch is None else overlay),
                      mock.patch.object(export_cache, "RETAIL_DAT_CONTENT", retail),
                      mock.patch.dict(export_cache.RETAIL_OUTPUT_UNCHANGED_FROM, {"new": "old"}, clear=True)):
                    return export_cache.export_datpipe_fingerprint(
                        export_cache._source_key(source), pack._dat_content_fingerprint(dats))

            old, new, other = (export_cache._source_key(source) for source in ("old", "new", "other"))
            self.assertEqual((key("new"), key("old"), key("other")), (old, old, other))
            self.assertEqual(key("new", b""), old, "a header-only overlay holds no patch")
            self.assertEqual(key("new", b"record"), new)
            (dats / "client_cell_1.dat").write_bytes(b"modified")
            self.assertEqual(key("new"), new)


if __name__ == "__main__":
    unittest.main()
