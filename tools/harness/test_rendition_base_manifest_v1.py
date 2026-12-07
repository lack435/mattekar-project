import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import make_fixtures


class BaseManifestV1Tests(unittest.TestCase):
    def setUp(self):
        (self.manifest, self.envelope_bytes, self.catalog_bytes,
         self.policy_bytes) = make_fixtures._base_pack()

    def test_round_trip_and_bind(self):
        parsed = base_manifest.parse(self.manifest.canonical_json())
        self.assertEqual(parsed.value, self.manifest.value)
        parsed.bind(self.envelope_bytes, self.catalog_bytes, self.policy_bytes)

    def test_checksum_omits_content_id(self):
        # A different base_content_id with a checksum recomputed over the OTHER fields
        # still parses (content-id is omitted from the preimage per ADR 3(4)), but the
        # bind() cross-check against the envelope PackContentId then rejects it.
        value = json.loads(self.manifest.canonical_json())
        value["base_content_id"] = "11" * 32
        image = (json.dumps(value, indent=2, sort_keys=True) + "\n").encode("ascii")
        reparsed = base_manifest.parse(image)
        with self.assertRaisesRegex(base_manifest.ManifestError, "content id"):
            reparsed.bind(self.envelope_bytes, self.catalog_bytes, self.policy_bytes)

    def test_bind_mismatches_reject(self):
        parsed = base_manifest.parse(self.manifest.canonical_json())
        with self.assertRaises(base_manifest.ManifestError):
            parsed.bind(self.envelope_bytes, self.catalog_bytes + b"x", self.policy_bytes)
        with self.assertRaisesRegex(base_manifest.ManifestError, "authority policy"):
            parsed.bind(self.envelope_bytes, self.catalog_bytes, self.policy_bytes + b" ")

    def test_reserved_and_fixed_names_reject(self):
        for image_name in ("bad-base-manifest-reserved.json",
                           "bad-base-manifest-reserved-case.json",
                           "bad-base-manifest-envelope-name.json"):
            with self.subTest(image=image_name):
                image = make_fixtures.record_fixtures()[image_name]
                with self.assertRaises(base_manifest.ManifestError):
                    base_manifest.parse(image)

    def test_publish_round_trips_byte_identically(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "rendition_manifest.json"
            self.manifest.publish(path)
            self.assertEqual(path.read_bytes(), self.manifest.canonical_json())


if __name__ == "__main__":
    unittest.main()
