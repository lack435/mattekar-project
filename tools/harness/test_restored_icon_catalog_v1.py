import json
import tempfile
import unittest
from pathlib import Path

from tools.interface_art import restored_icons_catalog as ric
from tools.rendition import catalog_v1 as catalog


def classic_spell_icon_key(did: int) -> catalog.AssetKey:
    """The Classic action-bar spell-icon target key (classic_catalog._portal_key)."""
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.did32(did),
        (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, "spell"),),
    )


def make_manifest(dids):
    return {
        "schema": ric.MANIFEST_SCHEMA,
        "recipe_id": ric.RECIPE_ID,
        "recipe_revision": 2,
        "icons": {
            f"0x{did:08X}": {
                "path": f"/Game/AcAssets/RuntimeRestored/Spell/{did:08X}.{did:08X}",
                "source_sha256": "aa" * 32,
                "authoring_sha256": "bb" * 32,
                "recipe_id": ric.RECIPE_ID,
                "recipe_revision": 2,
            }
            for did in dids
        },
    }


class RestoredIconCatalogTests(unittest.TestCase):
    def build(self, manifest):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / ric.MANIFEST_NAME).write_text(json.dumps(manifest), encoding="ascii")
            return ric._usage_specs(root)

    def test_builds_one_restored_provider_per_icon(self):
        dids = [0x06001034, 0x06001CF9, 0x060029C7]
        records, bundles = self.build(make_manifest(dids))
        catalog.build_catalog(records, bundles)
        self.assertEqual(len(records), len(dids))
        self.assertEqual(len(bundles), len(dids))
        for record in records:
            self.assertEqual(record.family, catalog.PresentationFamily.INTERFACE_ART)
            self.assertEqual(record.rendition, catalog.Rendition.RESTORED)
            self.assertEqual(record.expected_class, "/Script/Engine.Texture2D")
            self.assertEqual(len(record.paths), 1)
            self.assertEqual(record.provenance, catalog.ProvenanceKind.DERIVED_DAT)
        for bundle in bundles:
            self.assertEqual(len(bundle.members), 1)
            self.assertEqual(
                bundle.family_mask, 1 << int(catalog.PresentationFamily.INTERFACE_ART))
            self.assertEqual(bundle.rendition, catalog.Rendition.RESTORED)

    def test_target_key_matches_classic_icon_key(self):
        # The resolver walks down from the requested rendition on the SAME key, so a
        # Restored provider must target byte-identically to the Classic provider.
        did = 0x06001CF9
        records, _bundles = self.build(make_manifest([did]))
        self.assertEqual(
            records[0].target_key.canonical_bytes(),
            classic_spell_icon_key(did).canonical_bytes())

    def test_bundle_key_is_distinct_from_target_key(self):
        # A shared bundle key would merge Classic+Restored into a 2-member bundle and
        # violate the action-bar one-object-bundle resolver contract.
        did = 0x06001CF9
        records, bundles = self.build(make_manifest([did]))
        self.assertNotEqual(
            bundles[0].key.canonical_bytes(),
            records[0].target_key.canonical_bytes())

    def test_joins_with_classic_record_without_collision(self):
        did = 0x06001CF9
        restored_records, restored_bundles = self.build(make_manifest([did]))
        classic_key = classic_spell_icon_key(did)
        classic_record = catalog.RecordSpec(
            payload_key=classic_key, target_key=classic_key,
            family=catalog.PresentationFamily.INTERFACE_ART,
            rendition=catalog.Rendition.CLASSIC,
            expected_class="/Script/Engine.Texture2D",
            paths=(f"/Game/AcAssets/UI/SpellIcons/{did:08X}.{did:08X}",),
            bundle_key=classic_key, source_hash=b"\x11" * 32,
            authoring_hash=b"\x22" * 32, recipe_id="legacy-manifest-adapter",
            recipe_revision=1, provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat")
        classic_bundle = catalog.BundleSpec(
            key=classic_key, rendition=catalog.Rendition.CLASSIC,
            family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
            members=(catalog.BundleMemberSpec(classic_record.core_id()),),
            recipe_id="legacy-classic-bundle", recipe_revision=1)
        result = catalog.build_catalog(
            (classic_record,) + restored_records,
            (classic_bundle,) + restored_bundles)
        self.assertEqual(result.record_count, 2)
        self.assertEqual(result.bundle_count, 2)

    def test_rejects_invalid_schema(self):
        manifest = make_manifest([0x06001034])
        manifest["schema"] = "wrong"
        with self.assertRaises(ric.RestoredIconCatalogError):
            self.build(manifest)

    def test_rejects_non_icon_did(self):
        manifest = make_manifest([0x01000001])  # 0x01, not a 0x06 texture
        with self.assertRaisesRegex(ric.RestoredIconCatalogError, "0x06"):
            self.build(manifest)

    def test_rejects_path_outside_game_assets(self):
        manifest = make_manifest([0x06001034])
        manifest["icons"]["0x06001034"]["path"] = "/Engine/Foo.Foo"
        with self.assertRaisesRegex(ric.RestoredIconCatalogError, "path"):
            self.build(manifest)

    def test_rejects_wrong_recipe_id(self):
        manifest = make_manifest([0x06001034])
        manifest["icons"]["0x06001034"]["recipe_id"] = "some-other-recipe"
        with self.assertRaisesRegex(ric.RestoredIconCatalogError, "recipe"):
            self.build(manifest)


if __name__ == "__main__":
    unittest.main()
