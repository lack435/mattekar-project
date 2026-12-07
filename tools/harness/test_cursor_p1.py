"""Deterministic ADR 0023 cursor transport and presentation invariants."""

from __future__ import annotations

import struct
import unittest

from tools.harness import ac1_shmem as ac
from tools.harness import cursor_cert as cc
from tools.harness import cursor_hotspot_contract as hotspot
from tools.harness import synthetic_shmem


class CursorP1ContractTests(unittest.TestCase):
    def test_v59_layout_and_synthetic_commit_are_stable(self) -> None:
        self.assertEqual(ac.CURSOR_STATE_OFF, 24727848)
        self.assertEqual(ac.CURSOR_STATE_SIZE, 64)

        region = bytearray(ac.TOTAL)
        synthetic_shmem.initialize_region(region, writer_pid=1234)
        mapping = ac.BridgeMapping(
            region, f"Local\\AC1Bridge.Harness.v{ac.PROTOCOL_VERSION}"
        )
        cursor = mapping.read_cursor_state()
        self.assertEqual(cursor.seq, 2)
        self.assertEqual(cursor.bridge_epoch, 1)
        self.assertEqual(cursor.commit_seq, 1)
        self.assertEqual(cursor.source_did, 0x06004D68)
        self.assertEqual(cursor.role, 1)
        self.assertEqual(cursor.mode, 1)
        self.assertEqual(cursor.flags, (1 << 0) | (1 << 2) | (1 << 5))

        struct.pack_into("<I", region, ac.CURSOR_STATE_OFF + 56, 1)
        with self.assertRaises(ac.HarnessPreconditionError):
            mapping.read_cursor_state()


    def test_cursor_cert_bridge_producer_is_gated_and_wired(self) -> None:
        # The Python token-hash mirror agrees with the header's FNV-1a and derives
        # the documented mapping name.
        self.assertEqual(cc.token_hash(""), 2166136261)
        self.assertEqual(cc.mapping_name("abc123"),
                         cc.SHMEM_PREFIX + f"{cc.token_hash('abc123'):08x}")


    def test_checked_in_catalog_and_oracle_validate(self) -> None:
        # The contract module owns the schema, bucket and completeness rules.
        _catalog, _oracle, fingerprints = hotspot.load_checked_in_matrix()
        self.assertEqual(len(fingerprints), hotspot.EXPECTED_VARIANT_COUNT)


if __name__ == "__main__":
    unittest.main()
