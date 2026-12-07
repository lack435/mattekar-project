import unittest
from pathlib import Path

from tools.rendition import make_fixtures
from tools.rendition import provider_plan_v1 as provider_plan


_FIXTURE_DIR = Path(__file__).resolve().parents[2] / "tests" / "fixtures" / "rendition"


class ProviderPlanFixtureParityTests(unittest.TestCase):
    def test_committed_fixtures_match_generated_bytes(self):
        for name, payload, _ok in make_fixtures.provider_plan_fixture_specs():
            with self.subTest(name=name):
                self.assertEqual((_FIXTURE_DIR / name).read_bytes(), payload)

    def test_parser_polarity_matches_every_fixture(self):
        for name, _payload, expected_ok in make_fixtures.provider_plan_fixture_specs():
            image = (_FIXTURE_DIR / name).read_bytes()
            with self.subTest(name=name):
                if expected_ok:
                    provider_plan.parse_fixture(image)
                else:
                    with self.assertRaises(ValueError):
                        provider_plan.parse_fixture(image)

    def test_fixture_errors_are_normalized_to_provider_plan_error(self):
        image = (_FIXTURE_DIR / "bad-provider-plan-exact-invalid-tuple.json").read_bytes()
        with self.assertRaises(provider_plan.ProviderPlanError):
            provider_plan.parse_fixture(image)

    def test_reordered_fixture_retains_every_identity(self):
        canonical = provider_plan.parse_fixture(
            (_FIXTURE_DIR / "valid-provider-plan.json").read_bytes())
        reordered = provider_plan.parse_fixture(
            (_FIXTURE_DIR / "valid-provider-plan-reordered.json").read_bytes())
        self.assertEqual(canonical, reordered)


if __name__ == "__main__":
    unittest.main()
