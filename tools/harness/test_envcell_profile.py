"""envcell_profile: a cell's faces, bounds and openings from the installed exports."""
from __future__ import annotations

import struct
import unittest

from tools.world_art import envcell_profile as profile

SHAPE = 0x01230000
CELL = 0x019E0114
WALL, FLOOR = 0x08000166, 0x08000167


def acec(surfaces: tuple[int, ...]) -> bytes:
    body = struct.pack("<HI7fHHB", CELL & 0xFFFF, SHAPE, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0, 1, 0)
    body += struct.pack("<H", CELL & 0xFFFF) + struct.pack(f"<H{len(surfaces)}I", len(surfaces), *surfaces)
    return struct.pack("<4sII", b"ACEC", 5, 1) + struct.pack("<HIQB", CELL >> 16, 1, 12 + 15, 1) + body


def acep(patches, boxes, portals, version=5) -> bytes:
    shape = struct.pack("<IH", SHAPE, len(boxes))
    for polygon, (low, high) in boxes.items():
        shape += struct.pack("<H6f", polygon, *low, *high)
        if version >= 6:
            shape += struct.pack("<4f", 1.0, 0.0, 0.0, low[0])
    # No arch, no regions, no tunnel part with no masks and no openings.
    shape += bytes([0, 0, 0, 0, 0]) + struct.pack("<H", len(patches))
    for slot, normal, distance, outline in patches:
        shape += struct.pack("<H4fB", slot, *normal, distance, len(outline))
        shape += b"".join(struct.pack("<2f", *point) for point in outline)
    header = struct.pack("<4sIII", b"ACEP", version, 1, 1)
    cells = struct.pack("<HB", CELL & 0xFFFF, len(portals)) + b"".join(struct.pack("<HH", polygon, 0xFFFF) for polygon in portals)
    table = struct.pack("<HIQ", CELL >> 16, 1, len(header) + len(shape) + 14)
    return header + shape + table + cells


def wall(slot: int, x: float, low: float, high: float):
    """A wall facing +X at x, spanning y in [low, high] and z in [0, 3]; its frame is U = +Y, V = +Z."""
    return slot, (1.0, 0.0, 0.0), x, [(low, 0.0), (high, 0.0), (high, 3.0), (low, 3.0)]


class EnvCellProfileTest(unittest.TestCase):
    def read(self, patches, surfaces=(FLOOR, WALL), portals=(7,), version=5):
        cells = profile.read_cells(acec(surfaces))
        boxes, shape_patches, openings = profile.read_portals(
            acep(patches, {7: ((-2.0, 1.5, 0.0), (-2.0, 2.5, 3.0)), 9: ((0.0, 0.0, 0.0), (1.0, 1.0, 1.0))}, portals, version))
        shape, actual = cells[CELL]
        return profile.profile(shape_patches[shape], actual, boxes[shape], openings[CELL])

    def test_faces_on_one_plane_sum_and_bounds_take_the_shell_frame(self):
        floor = (0, (0.0, 0.0, 1.0), 0.0, [(-2.0, -1.0), (1.0, -1.0), (1.0, 2.5), (-2.0, 2.5)])
        low, high, faces, openings = self.read([wall(1, -2.0, -1.0, 1.5), wall(1, -2.00002, 1.5, 2.5), floor])
        self.assertEqual([(face[0], round(face[3], 3)) for face in faces], [(WALL, 10.5), (FLOOR, 10.5)])
        # The shell's own frame negates y: the walls span y in [-1, 2.5].
        self.assertEqual([round(v, 3) for v in low], [-2.0, -2.5, 0.0])
        self.assertEqual([round(v, 3) for v in high], [1.0, 1.0, 3.0])
        # Only the openings this cell links, not every portal polygon of its shape.
        self.assertEqual(openings, [((-2.0, 1.5, 0.0), (-2.0, 2.5, 3.0))])

    def test_a_v6_export_with_portal_planes_reads_the_same(self):
        floor = (0, (0.0, 0.0, 1.0), 0.0, [(-2.0, -1.0), (1.0, -1.0), (1.0, 2.5), (-2.0, 2.5)])
        patches = [wall(1, -2.0, -1.0, 1.5), floor]
        self.assertEqual(self.read(patches, version=6), self.read(patches))

    def test_a_face_resolves_its_actual_finish_through_the_slot(self):
        _, _, faces, _ = self.read([wall(0, -2.0, -1.0, 1.5)], surfaces=(WALL, FLOOR))
        self.assertEqual(faces[0][0], WALL)

    def test_planes_too_close_for_the_matcher_to_tell_apart_are_refused(self):
        with self.assertRaises(ValueError):
            self.read([wall(1, -2.0, -1.0, 1.5), wall(1, -2.0008, 1.5, 2.5)])


if __name__ == "__main__":
    unittest.main()
