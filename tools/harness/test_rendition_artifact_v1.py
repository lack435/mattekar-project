import hashlib
import os
import pathlib
import tempfile
import unittest

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog


class ArtifactTableV1Tests(unittest.TestCase):
    def entry(self, name, payload=b"payload"):
        return artifact.ArtifactEntry(name, len(payload), hashlib.sha256(payload).digest())

    def test_role_specific_trio_and_deterministic_hash(self):
        trio = tuple(self.entry(name) for name in (
            "Paks/pakchunk1-Windows.pak",
            "Paks/pakchunk1-Windows.utoc",
            "Paks/pakchunk1-Windows.ucas",
        ))
        loose = (
            self.entry("Loose/a.bin", b"a"),
            self.entry("Loose/b.bin", b"b"),
        )
        table = artifact.ArtifactTable(catalog.PackRole.LOCAL, trio, loose)
        self.assertEqual(table.table_hash(), table.table_hash())
        with self.assertRaisesRegex(artifact.ArtifactError, "chunk"):
            artifact.ArtifactTable(catalog.PackRole.BASE, trio, loose).table_hash()
        chunk10 = tuple(self.entry(name) for name in (
            "Paks/pakchunk10-Windows.pak",
            "Paks/pakchunk10-Windows.utoc",
            "Paks/pakchunk10-Windows.ucas",
        ))
        with self.assertRaisesRegex(artifact.ArtifactError, "chunk"):
            artifact.ArtifactTable(catalog.PackRole.LOCAL, chunk10, loose).table_hash()
        self.assertEqual(
            len(artifact.ArtifactTable(catalog.PackRole.DEVELOPMENT).table_hash()), 32
        )

    def test_path_attacks_and_case_collisions_reject(self):
        bad_names = (
            "C:/payload.bin", "//server/share.bin", "../payload.bin",
            "dir/../payload.bin", "dir/file:stream", "dir\\payload.bin",
            "/absolute.bin", "dir//payload.bin", "dir/trailing.",
        )
        for name in bad_names:
            with self.subTest(name=name), self.assertRaises(artifact.ArtifactError):
                artifact.normalized_relative_name(name)
        with self.assertRaisesRegex(artifact.ArtifactError, "case folding"):
            artifact.ArtifactTable(
                catalog.PackRole.DEVELOPMENT,
                loose=(self.entry("Loose/A.bin"), self.entry("loose/a.bin")),
            ).table_hash()

    def test_file_validation_binds_bytes_and_rejects_reparse(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            payload = root / "Loose" / "payload.bin"
            payload.parent.mkdir()
            payload.write_bytes(b"payload")
            table = artifact.ArtifactTable(
                catalog.PackRole.DEVELOPMENT,
                loose=(self.entry("Loose/payload.bin"),),
            )
            artifact.validate_artifact_files(root, table)
            payload.write_bytes(b"changed")
            with self.assertRaisesRegex(artifact.ArtifactError, "digest|length"):
                artifact.validate_artifact_files(root, table)
            target = root / "target.bin"
            target.write_bytes(b"payload")
            link = root / "Loose" / "link.bin"
            try:
                os.symlink(target, link)
            except OSError:
                return
            reparse_table = artifact.ArtifactTable(
                catalog.PackRole.DEVELOPMENT,
                loose=(self.entry("Loose/link.bin"),),
            )
            with self.assertRaisesRegex(artifact.ArtifactError, "symbolic/reparse"):
                artifact.validate_artifact_files(root, reparse_table)


if __name__ == "__main__":
    unittest.main()
