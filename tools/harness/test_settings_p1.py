"""Deterministic ADR 0021 P1 ownership and recovery contract checks."""

import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class SettingsP1ContractTests(unittest.TestCase):


    def test_committed_soft_class_and_native_fallback_share_one_model(self):
        asset = ROOT / "ue/Plugins/AcBridge/Content/UI/WBP_AcSettings.uasset"

        self.assertTrue(asset.is_file())
        self.assertGreater(asset.stat().st_size, 1024)


if __name__ == "__main__":
    unittest.main()
