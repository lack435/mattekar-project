from __future__ import annotations

import unittest

from tools.rendition import catalog_v1 as catalog
from tools.water import p2_catalog


class WaterP2CatalogTests(unittest.TestCase):
    def test_complete_restored_and_remastered_bundles_are_canonical(self) -> None:
        records, bundles = p2_catalog.build_specs()
        built = catalog.build_catalog(records, bundles)
        parsed = catalog.parse_mtrd(built.data)
        self.assertEqual(8, built.record_count)
        self.assertEqual(2, built.bundle_count)
        self.assertEqual(8, built.path_reference_count)
        self.assertEqual(2, parsed.sections[catalog.SectionKind.BUNDLES].count)
        self.assertEqual(
            {catalog.Rendition.RESTORED, catalog.Rendition.REMASTERED},
            {bundle.rendition for bundle in bundles},
        )
        for bundle in bundles:
            self.assertEqual(4, len(bundle.members))
            self.assertEqual(1 << int(catalog.PresentationFamily.WATER), bundle.family_mask)
            contracts = {
                record.provides_contract
                for record in records
                if record.bundle_key == bundle.key
            }
            self.assertEqual({
                "WaterPresentationBundleV1",
                "WaterRouteDefinitionV1",
                "WaterSurfaceMaterialV1",
                "WaterSurfaceResponseV1",
            }, contracts)
        restored = next(
            bundle for bundle in bundles
            if bundle.rendition == catalog.Rendition.RESTORED
        )
        remastered = next(
            bundle for bundle in bundles
            if bundle.rendition == catalog.Rendition.REMASTERED
        )
        self.assertEqual(2, len(restored.compatibility))
        self.assertEqual(1, len(remastered.compatibility))
        fallback = next(
            row for row in restored.compatibility
            if row.requested[int(catalog.PresentationFamily.WATER)]
            == catalog.Rendition.REMASTERED
        )
        self.assertEqual(
            catalog.Rendition.RESTORED,
            fallback.effective[int(catalog.PresentationFamily.WATER)],
        )


if __name__ == "__main__":
    unittest.main()
