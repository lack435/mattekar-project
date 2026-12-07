import copy
import json
import unittest

from tools.rendition import catalog_v1 as catalog
from tools.rendition import envelope_v1 as envelope
from tools.rendition import make_fixtures


class RenditionEnvelopeV1Tests(unittest.TestCase):
    def setUp(self):
        self.catalog = catalog.encode_mtrd(catalog.empty_sections())
        self.envelope = envelope.PackEnvelope.create(
            pack_id="classic-parity",
            role=catalog.PackRole.DEVELOPMENT,
            producer_id="mattekar-tools",
            producer_version="1.0.0",
            content_contract_min=1,
            content_contract_max=1,
            catalog_bytes=self.catalog,
            artifact_table_sha256=b"\0" * 32,
            provenance={},
        )

    def test_envelope_round_trips_and_binds_catalog(self):
        parsed = envelope.parse_envelope(self.envelope.canonical_json(), self.catalog)
        self.assertEqual(parsed.value, self.envelope.value)
        with self.assertRaisesRegex(envelope.EnvelopeError, "byte declaration|digest"):
            envelope.parse_envelope(self.envelope.canonical_json(), self.catalog + b"x")

    def test_unknown_missing_duplicate_and_nonfinite_members_reject(self):
        value = copy.deepcopy(self.envelope.value)
        value["unknown"] = 1
        with self.assertRaisesRegex(envelope.EnvelopeError, "unknown or missing"):
            envelope.parse_envelope(json.dumps(value).encode(), self.catalog)
        value = copy.deepcopy(self.envelope.value)
        del value["pack_id"]
        with self.assertRaisesRegex(envelope.EnvelopeError, "unknown or missing"):
            envelope.parse_envelope(json.dumps(value).encode(), self.catalog)
        duplicate = self.envelope.canonical_json().rstrip()[:-1] + b',"pack_id":"x"}'
        with self.assertRaisesRegex(envelope.EnvelopeError, "duplicate"):
            envelope.parse_envelope(duplicate, self.catalog)
        nonfinite = self.envelope.canonical_json().replace(b'"role": 2', b'"role": NaN')
        with self.assertRaisesRegex(envelope.EnvelopeError, "non-finite"):
            envelope.parse_envelope(nonfinite, self.catalog)
        surrogate = self.envelope.canonical_json().replace(
            b'"producer_version": "1.0.0"', b'"producer_version": "\\ud800"'
        )
        with self.assertRaisesRegex(envelope.EnvelopeError, "Unicode scalar"):
            envelope.parse_envelope(surrogate, self.catalog)

    def test_role_and_provenance_cannot_self_authorize(self):
        with self.assertRaisesRegex(envelope.EnvelopeError, "discovery root"):
            envelope.parse_envelope(
                self.envelope.canonical_json(), self.catalog,
                expected_role=catalog.PackRole.LOCAL,
            )
        value = copy.deepcopy(self.envelope.value)
        value["provenance"]["derived_dat"] = 1
        core = envelope.envelope_core_hash(value)
        value["envelope_core_hash"] = core.hex()
        value["pack_content_id"] = envelope.pack_content_id(
            core, bytes.fromhex(value["catalog_sha256"]),
            bytes.fromhex(value["artifact_table_sha256"]),
        ).hex()
        with self.assertRaisesRegex(envelope.EnvelopeError, "provenance"):
            envelope.parse_envelope(
                (json.dumps(value, sort_keys=True) + "\n").encode(), self.catalog
            )

    def test_identity_fields_cannot_be_forged_independently(self):
        for field in ("catalog_sha256", "artifact_table_sha256",
                      "envelope_core_hash", "pack_content_id"):
            with self.subTest(field=field):
                value = copy.deepcopy(self.envelope.value)
                value[field] = "11" * 32
                with self.assertRaises(envelope.EnvelopeError):
                    envelope.parse_envelope(
                        (json.dumps(value, sort_keys=True) + "\n").encode(), self.catalog
                    )

    def test_shared_envelope_fixtures_fail_closed(self):
        fixture_catalog = make_fixtures.build_valid_full()
        images = make_fixtures.envelope_fixtures(fixture_catalog)
        parsed = envelope.parse_envelope(
            images["valid-envelope.json"], fixture_catalog,
            expected_role=catalog.PackRole.DEVELOPMENT,
        )
        self.assertEqual(parsed.value["pack_id"], "fixture-pack")
        for name, image in images.items():
            if name == "valid-envelope.json":
                continue
            with self.subTest(name=name), self.assertRaises(envelope.EnvelopeError):
                envelope.parse_envelope(
                    image, fixture_catalog,
                    expected_role=catalog.PackRole.DEVELOPMENT,
                )


if __name__ == "__main__":
    unittest.main()
