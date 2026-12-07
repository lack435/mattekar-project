import pathlib
import unittest

from tools.rendition import make_fixtures


ROOT = pathlib.Path(__file__).resolve().parents[2]


class RenditionMakeFixturesTests(unittest.TestCase):
    def test_committed_catalog_and_envelope_fixtures_match_generated_bytes(self):
        fixture_root = ROOT / "tests" / "fixtures" / "rendition"
        catalogs = make_fixtures.fixtures()
        envelopes = make_fixtures.envelope_fixtures(catalogs["valid-full.mtrd"])
        for name, payload in {**catalogs, **envelopes}.items():
            with self.subTest(name=name):
                self.assertEqual((fixture_root / name).read_bytes(), payload)
        self.assertEqual(
            {path.name for path in fixture_root.glob("*.mtrd")}, set(catalogs))
        self.assertEqual(
            {path.name for path in fixture_root.glob("*envelope*.json")
             if "base-manifest" not in path.name},
            set(envelopes),
        )


if __name__ == "__main__":
    unittest.main()
