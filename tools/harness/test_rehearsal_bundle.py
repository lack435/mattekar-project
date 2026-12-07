"""A Shipping stage never picks up a stray Development runtime on its way into the player bundle.
(That a rehearsal bundle can never be published is tools/player_release.py's check, tested in
test_player_release.py.)"""

import contextlib
import io
import tempfile
import unittest
from pathlib import Path

from tools import make_product_bundle
from tools.rendition import cookless_install_v1
from tools.rendition import production_pack_v1 as production


def _quiet():
    return contextlib.redirect_stdout(io.StringIO())


def _stage(root: Path, *runtimes: str) -> Path:
    stage = root / "stage"
    binaries = stage / "Mattekar" / "Binaries" / "Win64"
    binaries.mkdir(parents=True)
    (stage / "Mattekar.exe").write_bytes(b"bootstrap")
    for name in runtimes:
        (binaries / name).write_bytes(name.encode("ascii"))
    return stage


class ShippingStageRuntimeTests(unittest.TestCase):
    def test_bundle_refuses_a_shipping_stage_carrying_a_development_runtime(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            make_product_bundle._require_shipping_stage(
                str(_stage(root / "ok", "Mattekar-Win64-Shipping.exe")))
            for runtimes in (("Mattekar.exe",), ("Mattekar-Win64-Shipping.exe", "Mattekar.exe")):
                with self.subTest(runtimes=runtimes), _quiet(), self.assertRaises(SystemExit):
                    make_product_bundle._require_shipping_stage(
                        str(_stage(root / "-".join(runtimes), *runtimes)))

    def test_stage_refresh_leaves_a_shipping_stage_alone(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            (repo / "ue" / "Binaries" / "Win64").mkdir(parents=True)
            (repo / "ue" / "Binaries" / "Win64" / "Mattekar.exe").write_bytes(b"development")

            shipping = _stage(root / "shipping", "Mattekar-Win64-Shipping.exe")
            self.assertFalse(cookless_install_v1.refresh_stage_runtime(repo, shipping))
            self.assertFalse(
                (shipping / "Mattekar" / "Binaries" / "Win64" / "Mattekar.exe").exists())

            development = _stage(root / "development", "Mattekar.exe")
            self.assertTrue(cookless_install_v1.refresh_stage_runtime(repo, development))
            self.assertEqual(
                (development / "Mattekar" / "Binaries" / "Win64" / "Mattekar.exe").read_bytes(),
                b"development")

    def test_stage_refresh_requires_a_development_binary_for_a_development_stage(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with self.assertRaises(production.ProductionPackError):
                cookless_install_v1.refresh_stage_runtime(
                    root / "repo", _stage(root / "development", "Mattekar.exe"))


if __name__ == "__main__":
    unittest.main()
