"""Restored Characters part providers (issue #2722): manifest -> Local catalog records."""
import json
import unittest
from pathlib import Path

from tools.characters import restored_part_catalog as parts
from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog

_BASE_DIR = (Path(__file__).resolve().parents[2] / "ue" / "Content" /
             "Mattekar" / "Rendition" / "Base")
HUMAN = 0x02000001


def _row(did, usage, family):
    return {
        "path": f"/Game/AcAssets/RuntimeRestored/{usage}/{did:08X}.{did:08X}",
        "source_sha256": "11" * 32,
        "authoring_sha256": "22" * 32,
        "recipe_id": family.RECIPE_ID,
        "recipe_revision": family.RECIPE_REVISION,
    }


def _manifest(**overrides):
    row = _row(HUMAN, "CharacterParts", parts)
    row.update(overrides.pop("row", {}))
    manifest = {
        "schema": parts.MANIFEST_SCHEMA,
        "recipe_id": parts.RECIPE_ID,
        "recipe_revision": parts.RECIPE_REVISION,
        "setups": {f"0x{HUMAN:08X}": row},
    }
    manifest.update(overrides)
    return json.dumps(manifest).encode("ascii")


class RestoredPartCatalogTests(unittest.TestCase):
    def test_each_human_setup_is_a_restored_characters_provider_on_the_classic_key(self):
        records, bundles = parts.build_specs(_manifest())
        self.assertEqual(len(records), 1)
        record = records[0]
        self.assertEqual(record.target_key, parts.setup_key(HUMAN))
        self.assertEqual(record.rendition, catalog.Rendition.RESTORED)
        self.assertEqual(record.provides_contract, "CharacterRestoredPartsV1")
        self.assertEqual(bundles[0].members[0].record_core_id, record.core_id())

    def test_committed_base_admits_the_parts_for_local_only(self):
        policy = authority.parse((_BASE_DIR / authority.SIDECAR_NAME).read_bytes())
        self.assertEqual(
            policy.resolve(parts.setup_key(HUMAN), catalog.PresentationFamily.CHARACTERS,
                           catalog.Rendition.RESTORED),
            authority.AuthorityMode.LOCAL_ONLY)

    def test_bad_manifests_are_rejected(self):
        cases = {
            "schema": _manifest(schema="other"),
            "other recipe": _manifest(recipe_id="restored-character-skin-v1"),
            "old revision": _manifest(recipe_revision=2),
            "other path": _manifest(row={"path": "/Game/AcAssets/RuntimeRestored/CharacterSkins/"
                                                 "02000001.02000001"}),
            "empty": _manifest(setups={}),
        }
        for name, payload in cases.items():
            with self.subTest(case=name), self.assertRaises(parts.RestoredPartCatalogError):
                parts.build_specs(payload)


if __name__ == "__main__":
    unittest.main()
