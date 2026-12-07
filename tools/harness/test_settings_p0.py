"""Deterministic ADR 0021 P0 contract checks."""

import unittest


def scope_token(*identity_parts: str) -> str:
    """Mirror the host's lowercase UTF-16-unit FNV-1a identity token."""
    hash_value = 14695981039346656037
    for value in "\n".join(identity_parts):
        normalized = value.lower() if "A" <= value <= "Z" else value
        hash_value ^= ord(normalized) & 0xFFFF
        hash_value = (hash_value * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"v1-{hash_value:016x}"


class SettingsP0ContractTests(unittest.TestCase):
    def test_account_and_character_scope_partitioning(self):
        # P3 will add the account-scope producer. P0 fixes and checks its arithmetic
        # contract here without claiming that the production binding store exists yet.
        endpoint = "test.example:9000"
        account = "DisposableAccount"
        account_scope = scope_token(endpoint, account)

        self.assertEqual(account_scope, "v1-90c9c8fce513fe53")

        # Character does not participate in the account token, so both characters
        # select one local binding section.
        self.assertEqual(account_scope, scope_token(endpoint.upper(), account.upper()))

        first_character = scope_token(endpoint, account, "FirstCharacter")
        second_character = scope_token(endpoint, account, "SecondCharacter")
        self.assertEqual(first_character, "v1-8023e939b690e6b6")
        self.assertEqual(second_character, "v1-9161bcceea4024a2")
        self.assertNotEqual(first_character, second_character)
        self.assertNotEqual(first_character, account_scope)
        self.assertNotEqual(second_character, account_scope)

        # Server and account both partition account-scoped bindings.
        self.assertNotEqual(account_scope, scope_token("other.example:9000", account))
        self.assertNotEqual(account_scope, scope_token(endpoint, "OtherAccount"))

        for token in (account_scope, first_character, second_character):
            self.assertRegex(token, r"^v1-[0-9a-f]{16}$")


if __name__ == "__main__":
    unittest.main()
