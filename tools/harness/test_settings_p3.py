"""Deterministic ADR 0021 P3 controls and input invariants."""

from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "stack"))
import credential_store  # noqa: E402


class SettingsP3ContractTests(unittest.TestCase):
    def test_account_token_omits_character_and_host_sets_both_scopes(self):
        endpoint = "test.example:9000"
        account = "DisposableAccount"
        account_scope = credential_store.derive_account_presentation_scope
        inventory_scope = credential_store.derive_inventory_presentation_scope
        self.assertEqual(account_scope(endpoint, account), "v1-90c9c8fce513fe53")
        self.assertEqual(
            account_scope(endpoint.upper(), account.upper()), account_scope(endpoint, account)
        )
        self.assertNotEqual(
            account_scope(endpoint, account),
            inventory_scope(endpoint, account, "FirstCharacter")
        )


if __name__ == "__main__":
    unittest.main()
