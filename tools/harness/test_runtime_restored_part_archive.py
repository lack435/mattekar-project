"""ACPJ v1 (Restored part joint table) record validation in the runtime-content archive reader."""
import io
import struct
import unittest

from tools import runtime_content_archive as archive

SETUP = 0x02000001


def _acpj(parents=(-1, 0, 1), *, setup=SETUP, reserved=0, tail=b"\0" * 8):
    payload = struct.pack("<4sHHIIII", b"ACPJ", 1, 0, 32, 4, len(parents), setup) + tail
    for parent in parents:
        payload += struct.pack("<hH", parent, reserved)
    return payload


def _validate(payload, source_id=SETUP, variant=1):
    # Through the kind dispatch: Skeleton records are ACRG rigs or ACPJ joint tables.
    archive._validate_payload(io.BytesIO(payload), 7, source_id, variant, 0, len(payload))


class RestoredPartJointArchiveTests(unittest.TestCase):
    def test_a_well_formed_joint_table_validates(self):
        _validate(_acpj())

    def test_identity_must_be_the_setup_at_variant_one(self):
        for kwargs in ({"source_id": 0x02000002}, {"variant": 0}):
            with self.subTest(**kwargs), self.assertRaises(archive.ArchiveError):
                _validate(_acpj(), **kwargs)

    def test_non_canonical_tables_are_rejected(self):
        for payload in (_acpj((-1, 1)), _acpj((-1, 5)), _acpj((-1, -2)), _acpj(reserved=1),
                        _acpj(tail=b"\1" + b"\0" * 7), _acpj()[:-2]):
            with self.subTest(payload=payload.hex()), self.assertRaises(archive.ArchiveError):
                _validate(payload)


if __name__ == "__main__":
    unittest.main()
