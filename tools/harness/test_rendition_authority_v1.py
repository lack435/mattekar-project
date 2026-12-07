import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog


def _key(did=0x0200004E):
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(did),
    )


class AuthorityV1Tests(unittest.TestCase):
    def setUp(self):
        self.override = authority.ExactOverride(
            _key(), catalog.PresentationFamily.WORLD_ART, catalog.Rendition.REMASTERED,
            authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE)
        self.scope = authority.ScopeDefault(
            catalog.Namespace.MATTEKAR, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED, authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL)
        self.policy = authority.BaseAuthorityPolicy.create(
            content_contract_revision=7, scope_defaults=[self.scope],
            exact_overrides=[self.override])

    def test_round_trip(self):
        reparsed = authority.parse(self.policy.canonical_json())
        self.assertEqual(reparsed.value, self.policy.value)

    def test_checksum_is_order_independent_but_input_order_is_canonical(self):
        # The checksum itself does not depend on row order...
        forward = authority.policy_checksum(7, [self.scope], [self.override])
        second = authority.ExactOverride(
            _key(0x0200004F), catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED, authority.AuthorityMode.BASE_ONLY)
        reverse = authority.policy_checksum(7, [self.scope], [self.override, second])
        forward_two = authority.policy_checksum(7, [self.scope], [second, self.override])
        self.assertEqual(reverse, forward_two)
        # ...but a parsed record whose arrays are not in canonical order is rejected,
        # because the on-disk bytes must be byte-unique (they feed the Base PackContentId).
        policy = authority.BaseAuthorityPolicy.create(
            content_contract_revision=7, exact_overrides=[self.override, second])
        shuffled = json.loads(policy.canonical_json())
        shuffled["exact_overrides"] = list(reversed(shuffled["exact_overrides"]))
        image = (json.dumps(shuffled, indent=2, sort_keys=True) + "\n").encode("ascii")
        with self.assertRaisesRegex(authority.AuthorityError, "canonical order"):
            authority.parse(image)

    def test_resolution_precedence(self):
        # exact override wins
        self.assertEqual(
            self.policy.resolve(_key(), catalog.PresentationFamily.WORLD_ART,
                                catalog.Rendition.REMASTERED),
            authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE)
        # pack scope default (mattekar Remastered)
        mattekar = catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.UI_ART,
                                    catalog.AssetIdentity.project_slug("thing"))
        self.assertEqual(
            self.policy.resolve(mattekar, catalog.PresentationFamily.WORLD_ART,
                                catalog.Rendition.REMASTERED),
            authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL)
        # built-in baseline: ac.* Classic -> LOCAL_ONLY, mattekar -> BASE_ONLY
        self.assertEqual(
            self.policy.resolve(_key(), catalog.PresentationFamily.WORLD_ART,
                                catalog.Rendition.CLASSIC),
            authority.AuthorityMode.LOCAL_ONLY)
        self.assertEqual(
            self.policy.resolve(mattekar, catalog.PresentationFamily.INTERFACE_ART,
                                catalog.Rendition.CLASSIC),
            authority.AuthorityMode.BASE_ONLY)
        # otherwise default deny
        self.assertIsNone(
            self.policy.resolve(_key(), catalog.PresentationFamily.WORLD_ART,
                                catalog.Rendition.RESTORED))

    def test_coexistence_cases_require_exact_override(self):
        higher = authority.ScopeDefault(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED, authority.AuthorityMode.LOCAL_ONLY)
        with self.assertRaisesRegex(authority.AuthorityError, "higher-rendition"):
            authority.BaseAuthorityPolicy.create(
                content_contract_revision=1, scope_defaults=[higher])
        replacement = authority.ScopeDefault(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.CLASSIC, authority.AuthorityMode.BASE_ONLY)
        with self.assertRaisesRegex(authority.AuthorityError, "replacement"):
            authority.BaseAuthorityPolicy.create(
                content_contract_revision=1, scope_defaults=[replacement])

    def test_overlap_and_duplicate_exact_reject(self):
        a = authority.ScopeDefault(catalog.Namespace.MATTEKAR,
                                   catalog.PresentationFamily.WORLD_ART,
                                   catalog.Rendition.CLASSIC, authority.AuthorityMode.BASE_ONLY)
        b = authority.ScopeDefault(catalog.Namespace.MATTEKAR,
                                   catalog.PresentationFamily.WORLD_ART,
                                   catalog.Rendition.CLASSIC, authority.AuthorityMode.BASE_ONLY,
                                   kind=catalog.AssetKind.UI_ART)
        with self.assertRaisesRegex(authority.AuthorityError, "overlap"):
            authority.BaseAuthorityPolicy.create(
                content_contract_revision=1, scope_defaults=[a, b])
        with self.assertRaisesRegex(authority.AuthorityError, "duplicate exact"):
            authority.BaseAuthorityPolicy.create(
                content_contract_revision=1, exact_overrides=[self.override, self.override])

    def test_shipping_gate_rejects_editor_only_modes(self):
        dev = authority.ExactOverride(_key(), catalog.PresentationFamily.WORLD_ART,
                                      catalog.Rendition.CLASSIC,
                                      authority.AuthorityMode.DEVELOPMENT_ONLY)
        authority.BaseAuthorityPolicy.create(
            content_contract_revision=1, exact_overrides=[dev])  # editor default is fine
        with self.assertRaisesRegex(authority.AuthorityError, "editor-only"):
            authority.BaseAuthorityPolicy.create(
                content_contract_revision=1, exact_overrides=[dev], for_shipping=True)

    def test_publish_round_trips_byte_identically(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "rendition_authority.json"
            self.policy.publish(path)
            self.assertEqual(path.read_bytes(), self.policy.canonical_json())


if __name__ == "__main__":
    unittest.main()
