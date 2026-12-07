import hashlib
import unittest
from pathlib import Path

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog_v1
from tools.rendition import catalog_v2
from tools.rendition import envelope_v2
from tools.rendition import make_fixtures
from tools.rendition import make_representation_v2_fixtures
from tools.rendition import representation_plan_v1 as representation


def _cooked(record):
    return representation.RepresentationRecordV2(
        record.core_id(), representation.RepresentationKind.COOKED_OBJECT,
        cooked_object_path=record.paths[0])


def _candidate(bundle, records, *, runtime_record=None):
    cooked_records = tuple(sorted((_cooked(record) for record in records),
                                  key=lambda row: row.core_id()))
    cooked = representation.RepresentationRoute(
        representation.RepresentationKind.COOKED_OBJECT, cooked_records)
    routes = (cooked,)
    if runtime_record is not None:
        runtime_rows = [runtime_record]
        runtime_rows.extend(_cooked(record) for record in records
                            if record.core_id() != runtime_record.semantic_core_id)
        runtime = representation.RepresentationRoute(
            representation.RepresentationKind.RUNTIME_ARCHIVE,
            tuple(sorted(runtime_rows, key=lambda row: row.core_id())))
        routes = (runtime, cooked)
    return representation.CandidateRepresentationsV2(bundle.core_id(), routes)


def _image():
    records, bundles = make_fixtures._full_specs()
    by_bundle = {record.bundle_key.canonical_bytes(): record for record in records}
    dependency_record = by_bundle[bundles[0].key.canonical_bytes()]
    if bundles[0].dependencies:
        dependency_record = by_bundle[bundles[0].dependencies[0].bundle_key.canonical_bytes()]
        parent_record = by_bundle[bundles[0].key.canonical_bytes()]
        parent_bundle, dependency_bundle = bundles[0], bundles[1]
    else:
        parent_bundle, dependency_bundle = bundles[1], bundles[0]
        parent_record = by_bundle[parent_bundle.key.canonical_bytes()]
        dependency_record = by_bundle[dependency_bundle.key.canonical_bytes()]
    runtime_reference = representation.RuntimeRecordReference(
        representation.ExactArchiveArtifact(
            hashlib.sha256(b"local-pack").digest(), catalog_v1.PackRole.LOCAL,
            "archives/fixture.accontent", 1234,
            hashlib.sha256(b"archive").digest()),
        "acsm", 1, representation.ArchiveRecordKind.ACSM_V1,
        dependency_record.target_key, representation.PresentationObjectKind.STATIC_MESH)
    runtime_record = representation.RepresentationRecordV2(
        dependency_record.core_id(), representation.RepresentationKind.RUNTIME_ARCHIVE,
        runtime=runtime_reference)
    candidates = (
        _candidate(parent_bundle, (parent_record, dependency_record)),
        _candidate(dependency_bundle, (dependency_record,), runtime_record=runtime_record),
    )
    built = catalog_v2.build_catalog(records, bundles, candidates)
    return built, candidates


class RenditionCatalogV2Tests(unittest.TestCase):
    def test_shared_fixtures_match_generator_and_parser_polarity(self):
        fixture_dir = (Path(__file__).resolve().parents[2] / "tests" / "fixtures" /
                       "rendition" / "adr0033-v2")
        generated = make_representation_v2_fixtures.fixtures()
        for name, payload in generated.items():
            with self.subTest(name=name):
                self.assertEqual((fixture_dir / name).read_bytes(), payload)
        valid_catalog = generated["valid-v2.mtrd"]
        catalog_v2.parse_mtrd(valid_catalog)
        with self.assertRaises(catalog_v1.CatalogError):
            catalog_v2.parse_mtrd(generated["bad-v2-route-id.mtrd"])
        with self.assertRaises(catalog_v1.CatalogError):
            catalog_v2.parse_mtrd(generated["bad-v2-dependency-order.mtrd"])
        envelope_v2.parse_envelope(
            generated["valid-envelope-v2.json"], valid_catalog,
            expected_role=catalog_v1.PackRole.DEVELOPMENT)
        with self.assertRaises(envelope_v2.EnvelopeError):
            envelope_v2.parse_envelope(
                generated["bad-envelope-v2-count.json"], valid_catalog,
                expected_role=catalog_v1.PackRole.DEVELOPMENT)
        representation.parse_policy(generated["valid-representation-policy.json"])
        with self.assertRaises(representation.RepresentationPlanError):
            representation.parse_policy(generated["bad-representation-policy-field.json"])

    def test_round_trip_preserves_v1_semantics_and_projects_routes(self):
        built, candidates = _image()
        parsed = catalog_v2.parse_mtrd(built.data)
        self.assertEqual(parsed.base.sections[catalog_v1.SectionKind.RECORDS].count, 2)
        self.assertEqual(len(parsed.representations), len(candidates))
        self.assertEqual(
            tuple(row.core_id() for row in parsed.representations),
            tuple(sorted(row.core_id() for row in candidates)))
        runtime = next(row for row in parsed.representations if len(row.routes) == 2)
        self.assertEqual(runtime.routes[0].representation,
                         representation.RepresentationKind.RUNTIME_ARCHIVE)
        self.assertEqual(runtime.routes[1].representation,
                         representation.RepresentationKind.COOKED_OBJECT)

    def test_tampered_route_identity_rejects(self):
        built, _ = _image()
        image = bytearray(built.data)
        descriptor = catalog_v1.MTRD_HEADER_BYTES + \
            (int(catalog_v2.SectionKind.REPRESENTATIONS) - 1) * catalog_v1.MTRD_SECTION.size
        section_offset = catalog_v1.MTRD_SECTION.unpack_from(image, descriptor)[3]
        # variable-row length + semantic candidate id + route count + route kind
        route_id_offset = section_offset + 4 + 32 + 4 + 1
        image[route_id_offset] ^= 1
        with self.assertRaises(catalog_v1.CatalogError):
            catalog_v2.parse_mtrd(bytes(image))

    def test_route_must_equal_transitive_semantic_closure(self):
        records, bundles = make_fixtures._full_specs()
        parent = next(bundle for bundle in bundles if bundle.dependencies)
        direct_record = next(record for record in records
                             if record.bundle_key == parent.key)
        incomplete = representation.CandidateRepresentationsV2(
            parent.core_id(), (representation.RepresentationRoute(
                representation.RepresentationKind.COOKED_OBJECT,
                (_cooked(direct_record),)),))
        complete = list(catalog_v2.cooked_only_representations(records, bundles))
        complete = [incomplete if candidate.semantic_candidate_core_id == parent.core_id()
                    else candidate for candidate in complete]
        with self.assertRaisesRegex(catalog_v1.CatalogError, "required semantic dependencies"):
            catalog_v2.build_catalog(records, bundles, complete)

    def test_v2_envelope_binds_eleven_counts_and_v2_domains(self):
        built, _ = _image()
        table = artifact.ArtifactTable(catalog_v1.PackRole.DEVELOPMENT)
        pack = envelope_v2.PackEnvelope.create(
            pack_id="fixture-v2", role=catalog_v1.PackRole.DEVELOPMENT,
            producer_id="mattekar-tools", producer_version="1.0.0",
            content_contract_min=8, content_contract_max=8,
            catalog_bytes=built.data, artifact_table_sha256=table.table_hash(),
            provenance={"derived_dat": 2})
        parsed = envelope_v2.parse_envelope(
            pack.canonical_json(), built.data,
            expected_role=catalog_v1.PackRole.DEVELOPMENT)
        self.assertEqual(parsed.value["catalog_schema"], 2)
        self.assertEqual(parsed.value["counts"]["representations"], 2)


if __name__ == "__main__":
    unittest.main()
