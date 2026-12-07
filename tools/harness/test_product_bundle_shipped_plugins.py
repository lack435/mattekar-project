"""The release writes what the host's mod scan checks a player's mod against (ADR 0050)."""

import json
import re
import tempfile
import unittest
from pathlib import Path

from tools import make_product_bundle

REPO = Path(__file__).resolve().parents[2]


class ShippedPluginsTests(unittest.TestCase):
    def test_engine_version_and_unique_sorted_plugin_names_from_the_receipt(self) -> None:
        with tempfile.TemporaryDirectory(prefix="shipped_plugins_") as folder:
            receipt = Path(folder, "Mattekar-Win64-Shipping.target")
            receipt.write_text(json.dumps({
                "TargetName": "Mattekar",
                "Version": {"MajorVersion": 5, "MinorVersion": 8, "PatchVersion": 3,
                            "Changelist": 0, "BranchName": "UE5"},
                "BuildPlugins": ["Paper2D", "AcBridge", "acl", "AcBridge"],
            }), encoding="utf-8")
            self.assertEqual(make_product_bundle.shipped_plugins(str(receipt)), {
                "engine_version": "5.8.3",
                "plugins": ["AcBridge", "acl", "Paper2D"],
            })

    def test_the_host_reads_the_file_the_release_writes(self) -> None:
        # Mirror check: the same file name, hand-kept in the bundler and the host's scanner.
        header = (REPO / "bridge" / "tools" / "mod_scan.h").read_text(encoding="utf-8")
        name = re.search(r'kShippedPluginsName\[\] = L"([^"]+)"', header).group(1)
        self.assertEqual(name, make_product_bundle.SHIPPED_PLUGINS_NAME)


if __name__ == "__main__":
    unittest.main()
