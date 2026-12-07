"""The mod kit a release publishes for UI mod authors (ADR 0050 section 2)."""

import json
import os
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

from tools import make_product_bundle


class ModKitTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory(prefix="mod_kit_")
        self.addCleanup(self.tmp.cleanup)
        self.repo = Path(self.tmp.name)
        self.source = self.repo / make_product_bundle.MOD_KIT_SOURCE
        (self.source / "Metadata").mkdir(parents=True)
        (self.source / "AssetRegistry.bin").write_bytes(b"registry" * 100)
        (self.source / "Metadata" / "DevelopmentAssetRegistry.bin").write_bytes(b"dev" * 100)
        # Release data a cook needs no more of (the containers) stays out of the kit.
        (self.source / "Mattekar-Windows.ucas").write_bytes(b"big")

    def write(self, name: str) -> Path:
        out = self.repo / name
        make_product_bundle.write_mod_kit(str(self.source), "5.8.3", "abc123", str(out))
        return out

    def test_the_kit_holds_the_registries_and_names_its_engine(self) -> None:
        kit = self.write("modkit.zip")
        with zipfile.ZipFile(kit) as archive:
            self.assertEqual(archive.namelist(), [
                "modkit.json", "AssetRegistry.bin", "Metadata/DevelopmentAssetRegistry.bin"])
            self.assertEqual(json.loads(archive.read("modkit.json")), {
                "schema": "mattekar.modkit.v1", "engine_version": "5.8.3",
                "mattekar_commit": "abc123"})
            self.assertEqual(archive.read("AssetRegistry.bin"), b"registry" * 100)

    def test_the_same_release_data_makes_the_same_archive(self) -> None:
        self.assertEqual(self.write("a.zip").read_bytes(), self.write("b.zip").read_bytes())

    def test_release_data_older_than_the_shipping_build_is_refused(self) -> None:
        receipt = self.repo / make_product_bundle.SHIPPING_RECEIPT
        receipt.parent.mkdir(parents=True)
        receipt.write_text("{}", encoding="utf-8")
        built = receipt.stat().st_mtime
        for name in make_product_bundle.MOD_KIT_FILES:  # cooked after the build
            os.utime(self.source / name, (built + 60, built + 60))
        registry = self.source / "AssetRegistry.bin"
        os.utime(registry, (receipt.stat().st_mtime - 60, receipt.stat().st_mtime - 60))
        with mock.patch.object(make_product_bundle.p, "die", side_effect=SystemExit) as die:
            with self.assertRaises(SystemExit):
                make_product_bundle._require_mod_kit_source(str(self.repo))
        self.assertIn("predates the Shipping build", die.call_args.args[0])
        os.utime(registry, (built + 60, built + 60))
        make_product_bundle._require_mod_kit_source(str(self.repo))
        # Every file the kit ships is checked, the development registry too.
        development = self.source / "Metadata" / "DevelopmentAssetRegistry.bin"
        os.utime(development, (receipt.stat().st_mtime - 60, receipt.stat().st_mtime - 60))
        with mock.patch.object(make_product_bundle.p, "die", side_effect=SystemExit) as die:
            with self.assertRaises(SystemExit):
                make_product_bundle._require_mod_kit_source(str(self.repo))
        self.assertIn("DevelopmentAssetRegistry.bin", die.call_args.args[0])

    def test_missing_release_data_is_refused(self) -> None:
        (self.source / "AssetRegistry.bin").unlink()
        with mock.patch.object(make_product_bundle.p, "die", side_effect=SystemExit) as die:
            with self.assertRaises(SystemExit):
                make_product_bundle._require_mod_kit_source(str(self.repo))
        self.assertIn("-createreleaseversion=Player", die.call_args.args[0])


if __name__ == "__main__":
    unittest.main()
