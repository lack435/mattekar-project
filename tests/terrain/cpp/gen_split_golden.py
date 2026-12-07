"""Generate ac_split_golden.txt -- cross-language parity vectors for AcTerrainMath.h.

Each line: `LbX LbY CellX CellY split` where split is 0/1 from the Python reference model
(terrain_model.ac_split_dir). The standalone C++ test (test_ac_terrain_math.cpp) reads this file and
asserts AcTerrainMath::AcSplitDir matches every line, and test_cpp_parity.py re-checks the committed
file against the live model. Regenerate (and review the diff) only when the split algorithm changes:

    python tests/terrain/cpp/gen_split_golden.py
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)

from tools.terrain_conformance import terrain_model as tm

# Pinned landblocks (from known_areas.json) + a spread of coordinates incl. the grid extremes so the
# int32 wrap is exercised across the full landblock range; every cell of each.
PINNED = [0xA9B4, 0x7A92, 0x283B, 0x869F, 0x0106, 0x99C1, 0xF0F0, 0x0A00]
SWEEP_LB = [0, 1, 63, 64, 127, 128, 200, 254]


def rows():
    seen = set()
    for word in PINNED:
        lbx, lby = (word >> 8) & 0xFF, word & 0xFF
        for cx in range(8):
            for cy in range(8):
                seen.add((lbx, lby, cx, cy))
    for lbx in SWEEP_LB:
        for lby in SWEEP_LB:
            for cx in range(8):
                for cy in range(8):
                    seen.add((lbx, lby, cx, cy))
    for (lbx, lby, cx, cy) in sorted(seen):
        yield lbx, lby, cx, cy, 1 if tm.ac_split_dir(lbx, lby, cx, cy) else 0


def main():
    out = os.path.join(HERE, "ac_split_golden.txt")
    lines = [f"{a} {b} {c} {d} {s}" for (a, b, c, d, s) in rows()]
    with open(out, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {len(lines)} golden rows -> {out}")


if __name__ == "__main__":
    main()
