"""The launch path reports the LOCAL player, not the first player-range object in view (#5156).

ac_worldstate reads a client's memory with ReadProcessMemory; these tests give it a fake memory
image instead, with a stranger's character ahead of the local player in the object table.
"""
from __future__ import annotations

import os
import struct
import sys
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "re" / "tools" / "frida"))

LOCAL = 0x50000099
STRANGER = 0x50000041
OBJMAINT = 0x10000000
BUCKETS = 0x10100000
NODES = 0x10200000
PLAYER_SYSTEM_INSTANCE = 0x10300000


class FakeReader:
    """A client image: an object table of `ids` (in walk order) and a CPlayerSystem global."""

    def __init__(self, ws, ids, local, via_pointer=False):
        self.memory = {}
        self.u32s = {}
        self.u32s[ws.BASE + ws.OBJMAINT_GLOBAL_RVA] = OBJMAINT
        table = OBJMAINT + ws.OBJMAINT_TABLE
        self.u32s[table + ws.HASHBASE_TABLESIZE] = 1
        self.u32s[table + ws.HASHBASE_MASK] = 0
        self.u32s[table + ws.HASHBASE_BUCKETS] = BUCKETS
        # One bucket holding a chain of every id, first to last.
        nodes = [NODES + 0x20 * index for index in range(len(ids))]
        self.u32s[BUCKETS] = nodes[0] if nodes else 0
        for index, node in enumerate(nodes):
            self.u32s[node + ws.NODE_ID] = ids[index]
            self.u32s[node + ws.NODE_HASHNEXT] = nodes[index + 1] if index + 1 < len(nodes) else 0
        system = ws.BASE + ws.PLAYER_SYSTEM_RVA
        if via_pointer:
            self.u32s[system] = PLAYER_SYSTEM_INSTANCE
            self.u32s[PLAYER_SYSTEM_INSTANCE + ws.PLAYER_SYSTEM_PLAYER_ID] = local
        else:
            self.u32s[system + ws.PLAYER_SYSTEM_PLAYER_ID] = local

    def u32(self, address):
        return self.u32s.get(address)

    def close(self):
        pass


@unittest.skipUnless(os.name == "nt", "ac_worldstate binds kernel32 at import")
class PlayerPresentTest(unittest.TestCase):
    def setUp(self):
        import ac_worldstate
        self.ws = ac_worldstate

    def present(self, ids, local, via_pointer=False):
        reader = FakeReader(self.ws, ids, local, via_pointer)
        with mock.patch.object(self.ws, "_Reader", lambda pid: reader):
            return self.ws.player_present(1234)

    def test_a_stranger_ahead_in_the_table_is_not_the_player(self):
        result = self.present([0x80000001, STRANGER, LOCAL], LOCAL)
        self.assertTrue(result["inWorld"])
        self.assertEqual(result["player"], LOCAL)
        self.assertEqual(result["count"], 3)

    def test_the_player_system_may_be_a_pointer_to_the_instance(self):
        self.assertEqual(self.present([STRANGER, LOCAL], LOCAL, via_pointer=True)["player"], LOCAL)

    def test_not_in_world_until_the_local_player_is_in_the_table(self):
        result = self.present([STRANGER], LOCAL)
        self.assertFalse(result["inWorld"])
        self.assertEqual(result["player"], 0)

    def test_an_unreadable_local_player_is_not_in_world(self):
        self.assertFalse(self.present([STRANGER, LOCAL], 0)["inWorld"])


@unittest.skipUnless(os.name == "nt", "ac_login binds Win32 at import")
class EnteredPlayerLineTest(unittest.TestCase):
    """launch_client parses its player_id from this line (stack_tools.py)."""

    def setUp(self):
        import ac_login
        self.line = ac_login.entered_player_line

    def test_the_entered_character_is_reported(self):
        line = self.line("0x50000099", {"inWorld": True, "player": LOCAL, "count": 40, "rva": "0x442adc"})
        self.assertIn("IN-WORLD: player 0x50000099, 40 objects", line)
        self.assertNotIn("WARNING", line)

    def test_a_disagreeing_native_read_is_named_not_reported(self):
        line = self.line("0x50000099", {"inWorld": True, "player": STRANGER, "count": 40, "rva": "0x442adc"})
        self.assertIn("IN-WORLD: player 0x50000099,", line)
        self.assertIn("WARNING", line)
        self.assertIn("0x50000041", line)

    def test_an_unsettled_native_read_still_reports_the_entered_character(self):
        self.assertIn("IN-WORLD: player 0x50000099 (bridge-confirmed", self.line("0x50000099", None))


if __name__ == "__main__":
    unittest.main()
