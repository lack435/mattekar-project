import hashlib
import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import active_record_v1 as active
from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import envelope_v1 as envelope
from tools.rendition import install_record_v1 as install
from tools.rendition import make_fixtures


def _slot(name, data):
    return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())


def _local(generation, tag):
    """Build a distinct Complete Local install record; return (content_id, bytes)."""
    catalog_bytes = make_fixtures.build_valid_full()
    trio = [_slot("pakchunk1-Windows.pak", b"pak" + tag),
            _slot("pakchunk1-Windows.utoc", b"utoc"),
            _slot("pakchunk1-Windows.ucas", b"ucas")]
    loose = [_slot("AcAssets/thing.uasset", b"thing" + tag)]
    table = artifact.ArtifactTable(catalog.PackRole.LOCAL, tuple(trio), tuple(loose))
    parcel = envelope.PackEnvelope.create(
        pack_id="local-pack", role=catalog.PackRole.LOCAL, producer_id="mattekar-tools",
        producer_version="1.0.0", content_contract_min=1, content_contract_max=10,
        catalog_bytes=catalog_bytes, artifact_table_sha256=table.table_hash(),
        provenance={"derived_dat": 2})
    envelope_bytes = parcel.canonical_json()
    record = install.InstallRecord.create(
        state=install.InstallState.COMPLETE, accepted_contract_revision=7,
        accepted_contract_min=1, accepted_contract_max=10,
        built_against_base_content_id=hashlib.sha256(b"base").digest(),
        required_capabilities=[], local_pack_id="local-pack",
        local_content_id=parcel.value["pack_content_id"],
        envelope=_slot(install.ENVELOPE_NAME, envelope_bytes),
        catalog_slot=_slot(install.CATALOG_NAME, catalog_bytes),
        containers=trio, loose=loose, producer_id="mattekar-tools",
        producer_version="1.0.0", corpus_id=hashlib.sha256(b"corpus").digest(),
        commit_generation=generation)
    return parcel.value["pack_content_id"], record.canonical_json()


class ActiveRecordV1Tests(unittest.TestCase):
    def setUp(self):
        self.id3, self.install3 = _local(3, b"3")
        self.id4, self.install4 = _local(4, b"4")
        self.id5, self.install5 = _local(5, b"5")
        self.active4 = active.ActivePackRecord.create(
            commit_generation=4, pack_id="local-pack", content_id=self.id4,
            install_record_sha256=hashlib.sha256(self.install4).digest(),
            previous_content_id=self.id3, previous_generation=3)
        self.active5 = active.ActivePackRecord.create(
            commit_generation=5, pack_id="local-pack", content_id=self.id5,
            install_record_sha256=hashlib.sha256(self.install5).digest(),
            previous_content_id=self.id4, previous_generation=4)

    def test_round_trip_and_derived_paths(self):
        parsed = active.parse(self.active5.canonical_json())
        self.assertEqual(parsed.value, self.active5.value)
        self.assertEqual(parsed.value["set_relative_path"], f"Sets/{self.id5}")
        self.assertEqual(parsed.value["install_record_path"], f"Sets/{self.id5}/install.json")

    def test_previous_link_rules(self):
        with self.assertRaisesRegex(active.ActiveError, "both be present or both absent"):
            active.ActivePackRecord.create(
                commit_generation=5, pack_id="local-pack", content_id=self.id5,
                install_record_sha256=hashlib.sha256(self.install5).digest(),
                previous_content_id=self.id4)
        with self.assertRaisesRegex(active.ActiveError, "below the commit generation"):
            active.ActivePackRecord.create(
                commit_generation=5, pack_id="local-pack", content_id=self.id5,
                install_record_sha256=hashlib.sha256(self.install5).digest(),
                previous_content_id=self.id4, previous_generation=5)
        with self.assertRaisesRegex(active.ActiveError, "differ"):
            active.ActivePackRecord.create(
                commit_generation=5, pack_id="local-pack", content_id=self.id5,
                install_record_sha256=hashlib.sha256(self.install5).digest(),
                previous_content_id=self.id5, previous_generation=4)

    def test_validate_requires_matching_complete_install(self):
        self.active5.validate(self.install5)
        with self.assertRaises(active.ActiveError):
            self.active5.validate(self.install4)  # wrong set

    def test_validate_pair(self):
        self.active5.validate_pair(self.install5, self.active4, self.install4)
        # a backup that is not the active's predecessor is rejected
        stray_id, stray_install = _local(4, b"stray")
        stray = active.ActivePackRecord.create(
            commit_generation=4, pack_id="local-pack", content_id=stray_id,
            install_record_sha256=hashlib.sha256(stray_install).digest())
        with self.assertRaisesRegex(active.ActiveError, "backup identity"):
            self.active5.validate_pair(self.install5, stray, stray_install)

    def test_ancestry_resolver_outcomes(self):
        resolver = active.MappingResolver(
            {(self.id4, 4): (self.active4.canonical_json(), self.install4)},
            frozenset({(self.id3, 3)}))
        self.active5.validate_ancestry(self.install5, resolver)  # retired terminal is fine
        missing = active.MappingResolver({})
        with self.assertRaisesRegex(active.ActiveError, "missing or corrupt"):
            self.active5.validate_ancestry(self.install5, missing)

    def test_missing_ancestor_in_the_middle_of_the_chain_rejects(self):
        # root (id5) -> resolved (id4) -> missing (id3): the mid-chain gap must reject,
        # not be treated as a retired terminal.
        resolver = active.MappingResolver(
            {(self.id4, 4): (self.active4.canonical_json(), self.install4)})
        with self.assertRaisesRegex(active.ActiveError, "missing or corrupt"):
            self.active5.validate_ancestry(self.install5, resolver)

    def test_cycle_is_rejected_even_through_a_retired_edge(self):
        # A -> B -> A, with the final (A, gen) reported Retired, must still reject.
        active_a = active.ActivePackRecord.create(
            commit_generation=5, pack_id="local-pack", content_id=self.id5,
            install_record_sha256=hashlib.sha256(self.install5).digest(),
            previous_content_id=self.id4, previous_generation=4)
        active_b = active.ActivePackRecord.create(
            commit_generation=4, pack_id="local-pack", content_id=self.id4,
            install_record_sha256=hashlib.sha256(self.install4).digest(),
            previous_content_id=self.id5, previous_generation=3)
        resolver = active.MappingResolver(
            {(self.id4, 4): (active_b.canonical_json(), self.install4)},
            frozenset({(self.id5, 3)}))
        with self.assertRaisesRegex(active.ActiveError, "cycle"):
            active_a.validate_ancestry(self.install5, resolver)

    def test_shared_fixtures_fail_closed(self):
        images = make_fixtures.record_fixtures()
        active.parse(images["valid-active.json"])
        for name in ("bad-active-checksum.json", "bad-active-setpath.json",
                     "bad-active-previous.json", "bad-active-version.json",
                     "bad-active-duplicate.json"):
            with self.subTest(name=name), self.assertRaises(active.ActiveError):
                active.parse(images[name])

    def test_publish_round_trips_byte_identically(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "active.json"
            self.active5.publish(path)
            self.assertEqual(path.read_bytes(), self.active5.canonical_json())


if __name__ == "__main__":
    unittest.main()
