"""Player-bundle Base identity publication regression tests."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from tools import make_product_bundle
from tools.rendition import base_manifest_v1 as base_manifest
from tools.harness.base_fixture import copy_checked_in_base
from tools.harness.optional_inputs import requires_authored_art


class ProductBundleBaseTests(unittest.TestCase):
    def test_script_entry_point_imports_bundle_dependencies(self):
        repo = Path(__file__).resolve().parents[2]
        result = subprocess.run(
            [sys.executable, str(repo / "tools" / "make_product_bundle.py"), "--help"],
            cwd=repo,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    @requires_authored_art
    def test_bundle_publishes_container_bound_base_identity(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            out = root / "bundle"
            staged = root / "staged"
            source_base = repo / "ue" / "Content" / "Mattekar" / "Rendition" / "Base"
            copy_checked_in_base(source_base)

            (staged / "Mattekar.exe").parent.mkdir(parents=True)
            (staged / "Mattekar.exe").write_bytes(b"bootstrap")
            staged_paks = staged / "Mattekar" / "Content" / "Paks"
            staged_paks.mkdir(parents=True)
            for name in make_product_bundle.production.BASE_CONTAINER_FILES:
                (staged_paks / name).write_bytes(name.encode("ascii"))
            stale_container_restore = staged_paks / ".Mattekar-Windows.pak.deadbeef.restore"
            stale_container_restore.write_bytes(b"stale")

            # Developer-stage Base state and interrupted transaction residue are not bundle inputs.
            stale_base = staged / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
            stale_base.mkdir(parents=True)
            (stale_base / "stale.txt").write_text("stale", encoding="ascii")
            stale_transaction = stale_base.parent / ".Base.deadbeef.staging"
            stale_transaction.mkdir()
            (stale_transaction / "stale.txt").write_text("stale", encoding="ascii")
            stale_release_transaction = stale_base.parent / ".BaseTransaction"
            stale_release_transaction.mkdir()
            (stale_release_transaction / "stale.txt").write_text("stale", encoding="ascii")
            for directory in ("BiomeCoverage", "BiomeFamilyDressing", "BiomeGroundFields",
                              "BiomeTownWear", "MeshRepCache", "WorldSets"):
                legacy = stale_base.parent / directory
                legacy.mkdir()
                (legacy / "fixture.bin").write_bytes(b"world component")

            make_product_bundle._copy_base_game(str(staged), str(out))
            content_id = make_product_bundle._publish_base_identity(str(repo), str(out))
            content_root = out / "game" / "Mattekar" / "Content"
            published = content_root / "Mattekar" / "Rendition" / "Base"

            self.assertTrue((published / base_manifest.CATALOG_NAME).is_file())
            self.assertEqual(
                make_product_bundle.production.validate_installed_base_release(content_root),
                content_id,
            )
            self.assertFalse((content_root / "Mattekar" / "Rendition" / "install.lock").exists())
            self.assertFalse((published.parent / ".Base.deadbeef.staging").exists())
            self.assertFalse((published.parent / ".BaseTransaction").exists())
            self.assertEqual({path.name for path in published.parent.iterdir()}, {"Base"})
            self.assertFalse((content_root / "Paks" / stale_container_restore.name).exists())
            make_product_bundle._bundle_inventory(str(out))


if __name__ == "__main__":
    unittest.main()
