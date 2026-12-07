import hashlib
import json
import pathlib
import tempfile
import unittest

from tools.rendition import catalog_v1 as catalog
from tools.rendition import classic_catalog
from tools.rendition import envelope_v1


class ClassicCatalogParityTests(unittest.TestCase):
    def write(self, root, name, value):
        (root / name).write_text(json.dumps(value), encoding="ascii")

    def fixture(self, root):
        self.write(root, "setup_meshes.json", {"0x02000001": "/Game/Setup.Setup"})
        self.write(root, "gfx_meshes.json", {"gfx": {
            "0x01000001": {"mesh": "/Game/Gfx.Gfx"}}})
        self.write(root, "item_icon_assets.json", {"icons": {
            "0x06000001": "/Game/Item.Item"}})
        self.write(root, "spell_icon_assets.json", {"icons": {
            "0x06000001": "/Game/Spell.Spell"}})
        self.write(root, "sound_assets.json", {"sounds": {
            "0x0A000001": "/Game/Sound.Sound"}})
        self.write(root, "envcell_meshes.json", {"0x00010000": "/Game/Env.Env"})
        self.write(root, "landblock_meshes.json", {"0x0001": "/Game/Land.Land"})
        self.write(root, "cursor_assets.json", {"variants": [{
            "source_did": "0x06000002", "mapping": "arrow", "platform_dpi": 96,
            "accessibility_scale_percent": 100, "texture": "/Game/Cursor.Cursor"}]})
        self.write(root, "preworld_art.json", {"icon": "/Game/06000003.06000003"})
        self.write(root, "override_assets.json", {"master": "/Game/Override.Override",
            "textures": {"0x05000001": "/Game/OverrideTex.OverrideTex"}})
        self.write(root, "palette_assets.json", {
            "master": "/Game/Palette.Palette",
            "dissolve_master": "/Game/Dissolve.Dissolve",
            "textures": {"0x06000004": {"index": "/Game/Index.Index"}}})
        self.write(root, "particle_assets.json", {
            "master": "/Game/Particle.Particle",
            "master_translucent": "/Game/ParticleT.ParticleT",
            "meshes": {"0x01000002": {"mesh": "/Game/PMesh.PMesh",
                                         "tex": "/Game/PTex.PTex"}}})
        self.write(root, "portalspace_assets.json", {"tunnel_mesh": "/Game/Tunnel.Tunnel"})
        self.write(root, "surface_assets.json", {"weather_mpc": "/Game/Weather.Weather"})
        self.write(root, "terrain_splat.json", {"material": "/Game/Terrain.Terrain"})
    def test_all_path_manifest_adapters_emit_a_deterministic_valid_catalog(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            self.fixture(root)
            first, first_envelope, first_report = classic_catalog.ClassicCatalogBuilder(root).build(None)
            second, second_envelope, second_report = classic_catalog.ClassicCatalogBuilder(root).build(None)
            self.assertEqual(first.data, second.data)
            self.assertEqual(first_envelope.value, second_envelope.value)
            self.assertEqual(first_report, second_report)
            self.assertEqual(first_report["source_path_reference_count"], 21)
            self.assertEqual(first_report["emitted_record_count"], 21)
            self.assertEqual(first_envelope.value["content_contract_min"], 7)
            self.assertEqual(first_envelope.value["content_contract_max"], 7)
            parsed = catalog.parse_mtrd(first.data)
            self.assertEqual(parsed.sections[catalog.SectionKind.RECORDS].count, 21)
            self.assertEqual(parsed.sections[catalog.SectionKind.COMPATIBILITY].count, 0)
            spell_key = catalog.AssetKey(
                catalog.Namespace.AC_PORTAL,
                catalog.AssetKind.ICON,
                catalog.AssetIdentity.did32(0x06000001),
                (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, "spell"),),
            )
            self.assertIn(spell_key, parsed.keys)
            envelope_v1.parse_envelope(first_envelope.canonical_json(), first.data)

    def test_a_new_unadapted_path_manifest_fails_parity(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            self.fixture(root)
            self.write(root, "new_family.json", {"asset": "/Game/New.New"})
            with self.assertRaisesRegex(classic_catalog.ClassicCatalogError, "unexplained"):
                classic_catalog.ClassicCatalogBuilder(root).build(None)

    def test_distribution_catalog_allows_the_adr_0012_portal_fallback(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            self.fixture(root)
            (root / "portalspace_assets.json").unlink()
            _result, _envelope, report = classic_catalog.ClassicCatalogBuilder(root).build(
                None, allowed_missing_manifests=("portalspace_assets.json",))
            self.assertEqual(report["source_path_reference_count"], 20)
            self.assertNotIn("portalspace_assets.json", report["per_manifest"])

    def test_conflicting_duplicate_source_metadata_rejects(self):
        builder = classic_catalog.ClassicCatalogBuilder(pathlib.Path("."))
        builder.manifest_hashes["fixture.json"] = hashlib.sha256(b"fixture").digest()
        key = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.TEXTURE,
            catalog.AssetIdentity.did32(0x06000001),
        )
        builder._add(
            "fixture.json", key, catalog.PresentationFamily.INTERFACE_ART,
            "/Game/Test.Test", "/Script/Engine.Texture2D", "/first",
        )
        with self.assertRaisesRegex(classic_catalog.ClassicCatalogError, "conflicting"):
            builder._add(
                "fixture.json", key, catalog.PresentationFamily.INTERFACE_ART,
                "/Game/Test.Test", "/Script/Engine.Texture", "/second",
            )

    def test_preworld_option_pointer_uses_the_semantic_key_after_reorder(self):
        first = {"heritages": [
            {"key": "aluvian", "illustration": "/Game/Aluvian.Aluvian"},
            {"key": "gharundim", "illustration": "/Game/Gharundim.Gharundim"},
        ]}
        reordered = {"heritages": list(reversed(first["heritages"]))}
        self.assertEqual(
            classic_catalog._stable_preworld_pointer(
                first, ("heritages", "0", "illustration")),
            ("heritages", "aluvian", "illustration"),
        )
        self.assertEqual(
            classic_catalog._stable_preworld_pointer(
                reordered, ("heritages", "1", "illustration")),
            ("heritages", "aluvian", "illustration"),
        )


if __name__ == "__main__":
    unittest.main()
