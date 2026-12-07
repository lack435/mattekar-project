"""Shared-fixture parity for the ADR 0028 authority/install/active records.

Asserts the Python reference parser's accept/reject polarity over every committed
`tests/fixtures/rendition/*.json` record fixture. The native `MattekarRendition`
parser and proof commandlet reproduce this exact list in the follow-up slice, so
this is the frozen reference the two implementations must agree on.
"""

import unittest
from pathlib import Path

from tools.rendition import active_record_v1 as active
from tools.rendition import authority_v1 as authority
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import install_record_v1 as install
from tools.rendition import make_fixtures

_FIXTURE_DIR = Path(__file__).resolve().parents[2] / "tests" / "fixtures" / "rendition"

_PARSERS = {
    "authority": (authority.parse, authority.AuthorityError),
    "manifest": (base_manifest.parse, base_manifest.ManifestError),
    "install": (install.parse, install.InstallError),
    "active": (active.parse, active.ActiveError),
}


class RecordFixtureParityTests(unittest.TestCase):
    def test_committed_fixtures_match_generated_bytes(self):
        # The committed fixtures must be exactly what make_fixtures produces, so a
        # regenerated set never silently drifts from what CI and the native mirror read.
        for name, payload, _kind, _ok in make_fixtures.record_fixture_specs():
            with self.subTest(name=name):
                self.assertEqual((_FIXTURE_DIR / name).read_bytes(), payload)

    def test_p2_spell_icon_preview_matches_generated_bytes(self):
        fixture_dir = _FIXTURE_DIR / "p2-spell-icon-preview"
        for name, payload in make_fixtures.p2_spell_icon_preview_fixtures().items():
            with self.subTest(name=name):
                self.assertEqual((fixture_dir / name).read_bytes(), payload)

    def test_p2_setup_mesh_preview_matches_generated_bytes(self):
        fixture_dir = _FIXTURE_DIR / "p2-setup-mesh-preview"
        for name, payload in make_fixtures.p2_setup_mesh_preview_fixtures().items():
            with self.subTest(name=name):
                self.assertEqual((fixture_dir / name).read_bytes(), payload)

    def test_restored_terrain_local_matches_generated_bytes(self):
        fixture_dir = _FIXTURE_DIR / "restored-terrain-local"
        for name, payload in make_fixtures.restored_terrain_local_fixtures().items():
            with self.subTest(name=name):
                self.assertEqual((fixture_dir / name).read_bytes(), payload)

    def test_restored_environment_local_matches_generated_bytes(self):
        fixture_dir = _FIXTURE_DIR / "restored-environment-local"
        for name, payload in make_fixtures.restored_environment_local_fixtures().items():
            with self.subTest(name=name):
                self.assertEqual((fixture_dir / name).read_bytes(), payload)

    def test_parser_polarity_matches_every_fixture(self):
        for name, _payload, kind, expected_ok in make_fixtures.record_fixture_specs():
            parse, error = _PARSERS[kind]
            image = (_FIXTURE_DIR / name).read_bytes()
            with self.subTest(name=name):
                if expected_ok:
                    parse(image)
                else:
                    with self.assertRaises(error):
                        parse(image)


if __name__ == "__main__":
    unittest.main()
