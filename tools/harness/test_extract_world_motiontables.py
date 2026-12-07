"""Offline tests for the ACE world setup -> motion-table extractor (issue #1731).

The extractor feeds datpipe's runtime rig corpus. `map` must stay each setup's most common table
(the committed map's primaries must not move when alternates were added), and `alternates` must
keep every other table, most common first, so datpipe can bake the raw animations only those
tables reach.
"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "re" / "tools"))

import extract_world_motiontables as extract  # noqa: E402


class BuildPayloadTests(unittest.TestCase):
    def test_primary_is_most_common_and_alternates_keep_the_rest(self):
        # Four weenies share the human setup: three with 0x09000001, one with 0x09000025.
        setup_of = {1: 0x02000001, 2: 0x02000001, 3: 0x02000001, 4: 0x02000001, 5: 0x02001907}
        mtable_of = {1: 0x09000001, 2: 0x09000025, 3: 0x09000001, 4: 0x09000001, 5: 0x090001A8}
        payload = extract.build_payload(setup_of, mtable_of, "fixture.sql")
        self.assertEqual(payload["map"], {"0x02000001": "0x09000001", "0x02001907": "0x090001A8"})
        self.assertEqual(payload["alternates"], {"0x02000001": ["0x09000025"]})
        self.assertEqual(payload["count"], 2)
        self.assertEqual(payload["source"], "fixture.sql")

    def test_alternates_are_ranked_by_weenie_count(self):
        setup_of = {n: 0x02001A16 for n in range(1, 7)}
        mtable_of = {1: 0x09000001, 2: 0x09000207, 3: 0x09000207, 4: 0x09000207,
                     5: 0x0900020E, 6: 0x0900020E}
        payload = extract.build_payload(setup_of, mtable_of, "fixture.sql")
        self.assertEqual(payload["map"]["0x02001A16"], "0x09000207")
        self.assertEqual(payload["alternates"]["0x02001A16"], ["0x0900020E", "0x09000001"])

    def test_a_tie_keeps_the_first_weenie_seen_as_primary(self):
        setup_of = {1: 0x02001A10, 2: 0x02001A10}
        mtable_of = {1: 0x09000207, 2: 0x0900020D}
        payload = extract.build_payload(setup_of, mtable_of, "fixture.sql")
        self.assertEqual(payload["map"]["0x02001A10"], "0x09000207")
        self.assertEqual(payload["alternates"]["0x02001A10"], ["0x0900020D"])

    def test_non_setup_non_table_and_unpaired_weenies_are_ignored(self):
        setup_of = {1: 0x01000001, 2: 0x02000002, 3: 0x02000003}
        mtable_of = {1: 0x09000001, 2: 0x0A000001}
        payload = extract.build_payload(setup_of, mtable_of, "fixture.sql")
        self.assertEqual(payload["map"], {})
        self.assertEqual(payload["alternates"], {})


class CommittedMapTests(unittest.TestCase):
    def test_committed_alternates_never_repeat_the_primary(self):
        import json
        data = json.loads((REPO / "re" / "tools" / "data" / "setup_motiontable.world.json")
                          .read_text(encoding="utf-8"))
        self.assertEqual(data["count"], len(data["map"]))
        for setup, tables in data["alternates"].items():
            self.assertIn(setup, data["map"])
            self.assertNotIn(data["map"][setup], tables, setup)
            self.assertEqual(len(tables), len(set(tables)), setup)


if __name__ == "__main__":
    unittest.main()
