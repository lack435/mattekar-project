"""Generate the compact shared ADR 0033 schema-v2 parser fixtures."""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1
from tools.rendition import catalog_v2
from tools.rendition import envelope_v2
from tools.rendition import make_fixtures
from tools.rendition import representation_plan_v1 as representation


def _image():
    records, bundles = make_fixtures._full_specs()
    by_bundle = {record.bundle_key.canonical_bytes(): record for record in records}
    parent_bundle = next(bundle for bundle in bundles if bundle.dependencies)
    dependency_bundle = next(bundle for bundle in bundles if not bundle.dependencies)
    parent_record = by_bundle[parent_bundle.key.canonical_bytes()]
    dependency_record = by_bundle[dependency_bundle.key.canonical_bytes()]

    dependency_keys = tuple(sorted(
        (parent_record.target_key, dependency_record.target_key),
        key=lambda value: value.canonical_bytes()))
    runtime_reference = representation.RuntimeRecordReference(
        representation.ExactArchiveArtifact(
            hashlib.sha256(b"local-pack").digest(), catalog_v1.PackRole.LOCAL,
            "archives/fixture.accontent", 1234,
            hashlib.sha256(b"archive").digest()),
        "acsm", 1, representation.ArchiveRecordKind.ACSM_V1,
        dependency_record.target_key, representation.PresentationObjectKind.STATIC_MESH,
        dependency_keys)
    runtime_record = representation.RepresentationRecordV2(
        dependency_record.core_id(), representation.RepresentationKind.RUNTIME_ARCHIVE,
        runtime=runtime_reference)
    dependency_cooked = representation.RepresentationRecordV2(
        dependency_record.core_id(), representation.RepresentationKind.COOKED_OBJECT,
        cooked_object_path=dependency_record.paths[0])
    dependency_runtime_route = representation.RepresentationRoute(
        representation.RepresentationKind.RUNTIME_ARCHIVE, (runtime_record,))
    dependency_cooked_route = representation.RepresentationRoute(
        representation.RepresentationKind.COOKED_OBJECT, (dependency_cooked,))
    dependency_candidate = representation.CandidateRepresentationsV2(
        dependency_bundle.core_id(), (dependency_runtime_route, dependency_cooked_route))
    parent_route = representation.RepresentationRoute(
        representation.RepresentationKind.COOKED_OBJECT,
        tuple(sorted((
            representation.RepresentationRecordV2(
                parent_record.core_id(), representation.RepresentationKind.COOKED_OBJECT,
                cooked_object_path=parent_record.paths[0]),
            dependency_cooked,
        ), key=lambda row: row.core_id())))
    parent_candidate = representation.CandidateRepresentationsV2(
        parent_bundle.core_id(), (parent_route,))
    return (catalog_v2.build_catalog(
        records, bundles, (parent_candidate, dependency_candidate)), runtime_reference)


def fixtures():
    built, runtime_reference = _image()
    bad_route = bytearray(built.data)
    descriptor = catalog_v1.MTRD_HEADER_BYTES + \
        (int(catalog_v2.SectionKind.REPRESENTATIONS) - 1) * catalog_v1.MTRD_SECTION.size
    section_offset = catalog_v1.MTRD_SECTION.unpack_from(bad_route, descriptor)[3]
    bad_route[section_offset + 4 + 32 + 4 + 1] ^= 1

    dependency_rows = tuple(
        struct.pack("<I", len(key.canonical_bytes())) + key.canonical_bytes()
        for key in runtime_reference.dependency_keys)
    dependency_tail = b"".join(dependency_rows)
    section_size = catalog_v1.MTRD_SECTION.unpack_from(bad_route, descriptor)[4]
    representation_bytes = built.data[section_offset:section_offset + section_size]
    assert len(dependency_rows) == 2 and representation_bytes.count(dependency_tail) == 1
    dependency_offset = section_offset + representation_bytes.index(dependency_tail)
    bad_dependency_order = bytearray(built.data)
    bad_dependency_order[dependency_offset:dependency_offset + len(dependency_tail)] = \
        dependency_rows[1] + dependency_rows[0]

    table = artifact.ArtifactTable(catalog_v1.PackRole.DEVELOPMENT)
    pack = envelope_v2.PackEnvelope.create(
        pack_id="fixture-v2", role=catalog_v1.PackRole.DEVELOPMENT,
        producer_id="mattekar-tools", producer_version="1.0.0",
        content_contract_min=8, content_contract_max=8,
        catalog_bytes=built.data, artifact_table_sha256=table.table_hash(),
        provenance={"derived_dat": 2})
    envelope_bytes = pack.canonical_json()
    envelope_value = json.loads(envelope_bytes)
    envelope_value["counts"]["representations"] += 1
    bad_envelope = (json.dumps(
        envelope_value, indent=2, sort_keys=True, ensure_ascii=True) + "\n").encode("ascii")

    policy = representation.RepresentationPolicyV1(
        representation.CONTENT_CONTRACT_REVISION,
        (representation.RepresentationPolicyScope(
            catalog_v1.Namespace.AC_PORTAL,
            catalog_v1.PresentationFamily.WORLD_ART,
            catalog_v1.Rendition.CLASSIC,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            catalog_v1.AssetKind.SETUP),),
        ())
    policy_bytes = policy.canonical_json()
    bad_policy_value = json.loads(policy_bytes)
    bad_policy_value["unexpected"] = True
    bad_policy = (json.dumps(
        bad_policy_value, indent=2, sort_keys=True, ensure_ascii=True) + "\n").encode("ascii")
    return {
        "valid-v2.mtrd": built.data,
        "bad-v2-route-id.mtrd": bytes(bad_route),
        "bad-v2-dependency-order.mtrd": bytes(bad_dependency_order),
        "valid-envelope-v2.json": envelope_bytes,
        "bad-envelope-v2-count.json": bad_envelope,
        "valid-representation-policy.json": policy_bytes,
        "bad-representation-policy-field.json": bad_policy,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path,
                        default=Path("tests/fixtures/rendition/adr0033-v2"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for name, payload in fixtures().items():
        (args.output / name).write_bytes(payload)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
