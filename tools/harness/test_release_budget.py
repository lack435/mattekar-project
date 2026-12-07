"""Cooked package size budget (tools/release_budget.py, #3510): a package over budget fails unless
listed, a listed one may not grow past its cap, and the list only shrinks."""

import json
import tempfile
import unittest
import unittest.mock
from pathlib import Path

from tools import release_budget as budget

BUDGET = 1000


class ReleaseBudgetTests(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.cooked = self.tmp / "Cooked"
        patcher = unittest.mock.patch.object(budget, "PACKAGE_BUDGET_BYTES", BUDGET)
        patcher.start()
        self.addCleanup(patcher.stop)

    def tearDown(self):
        import shutil
        shutil.rmtree(self.tmp, ignore_errors=True)

    def cook(self, files: dict[str, int]) -> None:
        for relative, size in files.items():
            path = self.cooked / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"x" * size)

    def check(self, exceptions: dict[str, int]) -> dict:
        listed = self.tmp / "exceptions.json"
        listed.write_text(json.dumps({"packages": exceptions}), encoding="ascii")
        return budget.check_cook(self.cooked, listed)

    def test_a_package_counts_all_its_files_and_metadata_is_skipped(self):
        self.cook({"Content/Art/SM_A.uasset": 100, "Content/Art/SM_A.uexp": 600,
                   "Content/Art/SM_A.ubulk": 200, "Content/Art/SM_A.m.ubulk": 50,
                   "Content/Art/SM_B.uasset": 10, "Metadata/DevelopmentAssetRegistry.bin": 5000})
        self.assertEqual(budget.cooked_package_sizes(self.cooked),
                         {"Content/Art/SM_A": 950, "Content/Art/SM_B": 10})
        self.assertEqual(self.check({})["packages"], 2)

    def test_an_unlisted_package_over_budget_fails(self):
        self.cook({"Content/Art/SM_Big.uasset": 300, "Content/Art/SM_Big.uexp": 900,
                   "Content/Art/SM_Small.uasset": 200})
        with self.assertRaisesRegex(budget.BudgetError, r"Content/Art/SM_Big: .*package budget"):
            self.check({})

    def test_the_shader_archive_is_not_a_package_budget(self):
        self.cook({"Content/ShaderArchive-Mattekar-PCD3D_SM6-PCD3D_SM6.ushaderbytecode": 5000})
        self.assertEqual(self.check({})["packages"], 1)

    def test_a_listed_package_may_not_grow_past_its_cap(self):
        self.cook({"Content/Art/SM_Big.uexp": 1500})
        self.assertEqual(self.check({"Content/Art/SM_Big": 1500})["excepted"], 1)
        self.cook({"Content/Art/SM_Big.uexp": 1600})
        with self.assertRaisesRegex(budget.BudgetError, "100 bytes over; grew past its exception cap"):
            self.check({"Content/Art/SM_Big": 1500})

    def test_a_small_overrun_names_its_exact_excess(self):
        # #3556: 1,047 bytes over an 86 MiB cap read "86.0 MiB ... cap of 86.0 MiB".
        self.cook({"Content/Art/SM_Edge.uexp": BUDGET + 3})
        with self.assertRaisesRegex(budget.BudgetError, r"\(1,003 bytes\), 3 bytes over the"):
            self.check({})

    def test_the_list_only_shrinks(self):
        self.cook({"Content/Art/SM_Fixed.uexp": 900})
        with self.assertRaisesRegex(budget.BudgetError, "SM_Fixed: now .* within budget; remove"):
            self.check({"Content/Art/SM_Fixed": 1500})
        with self.assertRaisesRegex(budget.BudgetError, "SM_Gone: listed as an exception but not cooked"):
            self.check({"Content/Art/SM_Gone": 1500})

    def test_a_cap_must_be_above_the_budget(self):
        self.cook({"Content/Art/SM_A.uexp": 10})
        with self.assertRaisesRegex(budget.BudgetError, "cap in bytes above"):
            self.check({"Content/Art/SM_A": BUDGET})

    def test_the_committed_exceptions_are_valid(self):
        with unittest.mock.patch.object(budget, "PACKAGE_BUDGET_BYTES", 32 * budget.MIB):
            self.assertTrue(budget.load_exceptions())

    def test_the_bundle_checks_only_the_cook_its_stage_was_paked_from(self):
        from tools import make_product_bundle
        import os
        staged = self.tmp / "Staged"
        pak = staged / "Mattekar" / "Content" / "Paks" / "Mattekar-Windows.pak"
        pak.parent.mkdir(parents=True)
        pak.write_bytes(b"pak")
        self.cook({"Metadata/DevelopmentAssetRegistry.bin": 5, "Content/Art/SM_Big.uexp": 1500})
        registry = self.cooked / "Metadata" / "DevelopmentAssetRegistry.bin"
        # make_product_bundle imports its own copy (tools/ is on its path).
        bundled = make_product_bundle.release_budget
        with unittest.mock.patch.object(bundled, "COOKED", self.cooked), \
                unittest.mock.patch.object(bundled, "EXCEPTIONS", self.tmp / "exceptions.json"), \
                unittest.mock.patch.object(bundled, "PACKAGE_BUDGET_BYTES", BUDGET):
            (self.tmp / "exceptions.json").write_text('{"packages": {}}', encoding="ascii")
            os.utime(registry, (pak.stat().st_mtime + 60,) * 2)
            with self.assertRaises(SystemExit):  # cooked again after staging
                make_product_bundle._require_size_budget(str(staged))
            os.utime(registry, (pak.stat().st_mtime - 60,) * 2)
            with self.assertRaises(SystemExit):  # the stage's own cook, over budget
                make_product_bundle._require_size_budget(str(staged))
            (self.tmp / "exceptions.json").write_text('{"packages": {"Content/Art/SM_Big": 1500}}',
                                                      encoding="ascii")
            make_product_bundle._require_size_budget(str(staged))

    def test_a_release_over_its_budget_is_refused(self):
        budget.check_release_stored(budget.RELEASE_BUDGET_BYTES)
        with self.assertRaisesRegex(budget.BudgetError, r"over the \d+ GiB release budget"):
            budget.check_release_stored(budget.RELEASE_BUDGET_BYTES + 1)


if __name__ == "__main__":
    unittest.main()
