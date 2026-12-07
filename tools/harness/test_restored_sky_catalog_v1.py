import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.environment import restored_sky_catalog as rsc


def manifest():
    return {"schema": "mattekar.runtime-restored-sky.v1", "sky": {"0x010015EF": {
        "texture_did": "0x060037DA",
        "path": "/Game/AcAssets/RuntimeRestored/Sky/010015EF.010015EF",
        "source_sha256": "01" * 32,
        "authoring_sha256": "11" * 32,
        "recipe_id": "restored-sky-stars-pinpoint-v1",
        "recipe_revision": 1,
    }}}


class RestoredSkyCatalogTests(unittest.TestCase):
    def build(self, value):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / rsc.MANIFEST_NAME).write_text(json.dumps(value), encoding="ascii")
            return rsc.family_specs(root)

    def test_builds_one_restored_environment_texture_provider(self):
        records, bundles = self.build(manifest())
        catalog.build_catalog(records, bundles)
        self.assertEqual((len(records), len(bundles)), (1, 1))
        record = records[0]
        self.assertEqual(record.family, catalog.PresentationFamily.ENVIRONMENT)
        self.assertEqual(record.rendition, catalog.Rendition.RESTORED)
        self.assertEqual(record.expected_class, "/Script/Engine.Texture2D")
        self.assertEqual(record.provenance, catalog.ProvenanceKind.DERIVED_DAT)
        self.assertEqual(record.license_id, "local-dat")
        self.assertEqual(record.provides_contract, "EnvironmentCelestialTextureV1")
        self.assertEqual(bundles[0].family_mask, 1 << int(catalog.PresentationFamily.ENVIRONMENT))

    def test_target_key_is_the_star_gfx_celestial_texture_key(self):
        records, _ = self.build(manifest())
        # The UE sky parses exactly this layout: AC_PORTAL TEXTURE, the star GfxObj DID, and
        # one USAGE_ROLE qualifier "celestial-tex".
        expected = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.TEXTURE,
            catalog.AssetIdentity.did32(0x010015EF),
            (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, "celestial-tex"),),
        )
        self.assertEqual(records[0].target_key.canonical_bytes(), expected.canonical_bytes())
        (target, family, rendition), = rsc.production_authority_targets()
        self.assertEqual(target.canonical_bytes(), expected.canonical_bytes())
        self.assertEqual((family, rendition),
                         (catalog.PresentationFamily.ENVIRONMENT, catalog.Rendition.RESTORED))

    def test_rejects_wrong_schema(self):
        value = manifest()
        value["schema"] = "mattekar.runtime-restored-particles.v1"
        with self.assertRaisesRegex(rsc.RestoredSkyCatalogError, "schema"):
            self.build(value)

    def test_rejects_changed_gfx_texture_mapping(self):
        value = manifest()
        value["sky"]["0x010015EF"]["texture_did"] = "0x06000001"
        with self.assertRaisesRegex(rsc.RestoredSkyCatalogError, "mapping"):
            self.build(value)

    def test_rejects_missing_star_tile(self):
        value = manifest()
        value["sky"] = {}
        with self.assertRaisesRegex(rsc.RestoredSkyCatalogError, "fixed star tile"):
            self.build(value)

    def test_rejects_path_outside_restored_sky(self):
        value = manifest()
        value["sky"]["0x010015EF"]["path"] = "/Game/AcAssets/RuntimeRestored/Particles/010015EF.010015EF"
        with self.assertRaisesRegex(rsc.RestoredSkyCatalogError, "medium/path"):
            self.build(value)

    def test_rejects_other_recipe(self):
        for field, wrong in (("recipe_id", "restored-effects-linear-lanczos-v1"), ("recipe_revision", 2)):
            value = manifest()
            value["sky"]["0x010015EF"][field] = wrong
            with self.subTest(field=field), self.assertRaisesRegex(rsc.RestoredSkyCatalogError, "recipe"):
                self.build(value)


if __name__ == "__main__":
    unittest.main()
