"""Combined all-family Local installer: every family unions into one catalog.

Guards the `family_specs()` refactor on each per-family installer and the
collision-free union in combined_install_v1. catalog.build_catalog enforces no
duplicate record/bundle keys and exact 1:1 record<->bundle membership, so a
successful build over every family is the coexistence assertion.
"""

import tempfile
import unittest
from pathlib import Path

from tools.biome import provider_catalog_v1 as restored_environment
from tools.rendition import catalog_v1 as catalog
from tools.rendition import combined_install_v1 as combined
from tools.harness.restored_texture_fixtures import write_restored_manifests

_REVIEWED_BINDINGS = (Path(__file__).resolve().parents[2] / "tools" / "biome" / "data"
                      / "species_bindings_v1.json")


class CombinedInstallV1Tests(unittest.TestCase):
    def test_each_family_exposes_one_nominal_record_and_bundle(self):
        for family in combined.FAMILIES:
            records, bundles = family.family_specs()
            self.assertEqual(len(records), 1, family.__name__)
            self.assertEqual(len(bundles), 1, family.__name__)

    def test_all_families_union_into_one_catalog(self):
        records = []
        bundles = []
        for family in combined.FAMILIES:
            family_records, family_bundles = family.family_specs()
            records.extend(family_records)
            bundles.extend(family_bundles)
        self.assertEqual(len(records), len(combined.FAMILIES))
        self.assertEqual(len(bundles), len(combined.FAMILIES))
        # build_catalog raises on duplicate keys / mismatched membership; a clean
        # build proves the families carry distinct asset keys and coexist.
        built = catalog.build_catalog(tuple(records), tuple(bundles))
        self.assertGreater(len(built.data), 0)

    def test_build_combined_catalog_writes_a_parseable_catalog(self):
        with tempfile.TemporaryDirectory() as tmp:
            # The Restored Environment bundle comes from the loose set's species bindings.
            bindings = Path(tmp) / "AcAssets" / restored_environment.BINDINGS_RELATIVE_PATH
            bindings.parent.mkdir(parents=True)
            bindings.write_bytes(_REVIEWED_BINDINGS.read_bytes())
            restored_count = write_restored_manifests(Path(tmp) / "AcAssets")
            out = combined.build_combined_catalog(
                Path(tmp) / "rendition_catalog.bin", Path(tmp) / "AcAssets")
            built = catalog.parse_mtrd(out.read_bytes())
            environment_records, _ = restored_environment.build_specs(bindings.read_bytes())
            self.assertEqual(built.sections[catalog.SectionKind.RECORDS].count,
                             len(combined.FAMILIES) + len(environment_records) + restored_count)


if __name__ == "__main__":
    unittest.main()
