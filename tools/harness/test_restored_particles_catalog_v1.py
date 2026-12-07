import json
import tempfile
import unittest
from pathlib import Path

from tools.effects import restored_particles_catalog as rpc
from tools.rendition import catalog_v1 as catalog


def manifest():
    particles = {}
    for index, (gfx, texture) in enumerate((
            (0x01000FC4, 0x06003AB4),
            (0x010010F2, 0x06004438),
            (0x01001101, 0x06004D92))):
        particles[f"0x{gfx:08X}"] = {
            "texture_did": f"0x{texture:08X}",
            "path": (f"/Game/AcAssets/RuntimeRestored/Particles/{gfx:08X}.{gfx:08X}"),
            "additive": True,
            "source_sha256": f"{index + 1:02x}" * 32,
            "authoring_sha256": f"{index + 17:02x}" * 32,
            "recipe_id": rpc.RECIPE_ID,
            "recipe_revision": 1,
        }
    return {"schema": rpc.MANIFEST_SCHEMA, "particles": particles}


class RestoredParticleCatalogTests(unittest.TestCase):
    def build(self, value):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / rpc.MANIFEST_NAME).write_text(json.dumps(value), encoding="ascii")
            return rpc.family_specs(root)

    def test_builds_three_restored_effect_texture_providers(self):
        records, bundles = self.build(manifest())
        catalog.build_catalog(records, bundles)
        self.assertEqual(len(records), 3)
        self.assertEqual(len(bundles), 3)
        self.assertTrue(all(r.family == catalog.PresentationFamily.EFFECTS for r in records))
        self.assertTrue(all(r.rendition == catalog.Rendition.RESTORED for r in records))
        self.assertTrue(all(r.expected_class == "/Script/Engine.Texture2D" for r in records))

    def test_target_key_matches_classic_particle_texture_key(self):
        records, _ = self.build(manifest())
        expected = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.TEXTURE,
            # Classic catalog keys particle texture leaves by their owning Gfx DID.
            catalog.AssetIdentity.did32(0x01000FC4),
            (catalog.AssetQualifier(
                catalog.QualifierTag.USAGE_ROLE, "particle-assets-tex"),),
        )
        actual = next(r.target_key for r in records
                      if r.paths[0].endswith("01000FC4.01000FC4"))
        self.assertEqual(actual.canonical_bytes(), expected.canonical_bytes())

    def test_production_authority_targets_do_not_depend_on_import_sidecar(self):
        with tempfile.TemporaryDirectory() as temporary:
            targets = rpc.production_authority_targets(Path(temporary))
        self.assertEqual(len(targets), 3)
        self.assertTrue(all(family == catalog.PresentationFamily.EFFECTS and
                            rendition == catalog.Rendition.RESTORED
                            for _target, family, rendition in targets))

    def test_rejects_non_additive_row(self):
        value = manifest()
        value["particles"]["0x01000FC4"]["additive"] = False
        with self.assertRaisesRegex(rpc.RestoredParticleCatalogError, "medium"):
            self.build(value)

    def test_rejects_changed_gfx_texture_mapping(self):
        value = manifest()
        value["particles"]["0x01000FC4"]["texture_did"] = "0x06000001"
        with self.assertRaisesRegex(rpc.RestoredParticleCatalogError, "mapping"):
            self.build(value)

    def test_rejects_non_object_manifest_root(self):
        with self.assertRaisesRegex(rpc.RestoredParticleCatalogError, "schema"):
            self.build([])

    def test_rejects_path_outside_restored_effects(self):
        value = manifest()
        value["particles"]["0x01000FC4"]["path"] = "/Engine/Foo.Foo"
        with self.assertRaisesRegex(rpc.RestoredParticleCatalogError, "medium/path"):
            self.build(value)


if __name__ == "__main__":
    unittest.main()
