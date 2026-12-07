import hashlib
import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.rendition import install_record_v1 as install
from tools.rendition import make_fixtures


def _dump(value):
    return (json.dumps(value, indent=2, sort_keys=True) + "\n").encode("ascii")


class InstallRecordV1Tests(unittest.TestCase):
    def setUp(self):
        self.record, self.envelope_bytes, self.catalog_bytes = make_fixtures._local_pack()

    def test_round_trip_and_bind(self):
        parsed = install.parse(self.record.canonical_json())
        self.assertEqual(parsed.value, self.record.value)
        parsed.bind(self.envelope_bytes, self.catalog_bytes)

    def test_cookless_zero_container_record_round_trips(self):
        record, envelope_bytes, catalog_bytes = make_fixtures._local_pack(cookless=True)
        parsed = install.parse(record.canonical_json())
        self.assertEqual(parsed.containers, ())
        self.assertEqual(parsed.value, record.value)
        parsed.bind(envelope_bytes, catalog_bytes)

    def test_partial_or_extra_container_trio_is_rejected(self):
        # A Local set is the full 3-container trio (hybrid) or zero (cookless);
        # 1, 2, or 4 containers is a malformed partial trio.
        containers = json.loads(self.record.canonical_json())["containers"]
        for probe_containers in (containers[:1], containers[:2], containers + containers[:1]):
            probe = json.loads(self.record.canonical_json())
            probe["containers"] = probe_containers
            with self.assertRaisesRegex(install.InstallError, "zero or three"):
                install.parse(_dump(probe))

    def test_record_version_must_be_one(self):
        value = json.loads(self.record.canonical_json())
        value["record_version"] = 2
        with self.assertRaisesRegex(install.InstallError, "version"):
            install.parse(_dump(value))

    def test_capability_checksum_is_order_independent(self):
        one = install.RequiredCapability(
            catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                             catalog.AssetIdentity.project_slug("a")),
            hashlib.sha256(b"a").digest())
        two = install.RequiredCapability(
            catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                             catalog.AssetIdentity.project_slug("b")),
            hashlib.sha256(b"b").digest())
        forward = install.install_checksum(
            self.record.value, [one, two], self.record.envelope, self.record.catalog,
            self.record.containers, self.record.loose)
        reverse = install.install_checksum(
            self.record.value, [two, one], self.record.envelope, self.record.catalog,
            self.record.containers, self.record.loose)
        self.assertEqual(forward, reverse)

    def test_bind_catalog_mismatch_rejects(self):
        parsed = install.parse(self.record.canonical_json())
        with self.assertRaises(install.InstallError):
            parsed.bind(self.envelope_bytes, self.catalog_bytes + b"x")

    def test_bind_producer_mismatch_rejects_after_valid_checksum(self):
        # A structurally valid record whose producer_version does not match the
        # envelope: recompute a valid checksum so bind() (not the checksum) rejects.
        value = json.loads(self.record.canonical_json())
        value["producer_version"] = "9.9.9"
        value["install_record_checksum"] = install.install_checksum(
            value, self.record.capabilities, self.record.envelope, self.record.catalog,
            self.record.containers, self.record.loose).hex()
        rebuilt = install.parse(_dump(value))
        with self.assertRaisesRegex(install.InstallError, "producer"):
            rebuilt.bind(self.envelope_bytes, self.catalog_bytes)

    def test_noncanonical_capability_order_is_rejected(self):
        value = self.record.value
        caps = [
            install.RequiredCapability(
                catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                 catalog.AssetIdentity.project_slug("cap-a")),
                hashlib.sha256(b"a").digest()),
            install.RequiredCapability(
                catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                 catalog.AssetIdentity.project_slug("cap-b")),
                hashlib.sha256(b"b").digest()),
        ]
        rebuilt = install.InstallRecord.create(
            state=install.InstallState.COMPLETE,
            accepted_contract_revision=value["accepted_contract_revision"],
            accepted_contract_min=value["accepted_contract_min"],
            accepted_contract_max=value["accepted_contract_max"],
            built_against_base_content_id=bytes.fromhex(value["built_against_base_content_id"]),
            required_capabilities=caps, local_pack_id=value["local_pack_id"],
            local_content_id=bytes.fromhex(value["local_content_id"]),
            envelope=self.record.envelope, catalog_slot=self.record.catalog,
            containers=self.record.containers, loose=self.record.loose,
            producer_id=value["producer_id"], producer_version=value["producer_version"],
            corpus_id=bytes.fromhex(value["corpus_id"]),
            commit_generation=value["commit_generation"])
        shuffled = json.loads(rebuilt.canonical_json())
        shuffled["required_capabilities"] = list(reversed(shuffled["required_capabilities"]))
        with self.assertRaisesRegex(install.InstallError, "canonical order"):
            install.parse(_dump(shuffled))

    def test_shared_fixtures_fail_closed(self):
        images = make_fixtures.record_fixtures()
        for name in ("bad-install-reserved.json", "bad-install-dup-capability.json",
                     "bad-install-checksum.json", "bad-install-version.json"):
            with self.subTest(name=name), self.assertRaises(install.InstallError):
                install.parse(images[name])

    def test_publish_round_trips_byte_identically(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "install.json"
            self.record.publish(path)
            self.assertEqual(path.read_bytes(), self.record.canonical_json())


if __name__ == "__main__":
    unittest.main()
