#!/usr/bin/env python3
"""Regenerate the small, DAT-independent ADR 0026 map-pack fixture."""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from map_pack import build_pack  # noqa: E402


REPO = Path(__file__).resolve().parents[2]
DEFAULT_OUTPUT = REPO / "tests" / "fixtures" / "map"


def write_sources(output: Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    words = (0x0000, 0x0001, 0x0100, 0x0101)
    height_table = [float(index) * 0.25 for index in range(256)]
    with (output / "terrain_world.bin").open("wb") as stream:
        stream.write(struct.pack("<4sIHfII", b"ACTW", 1, 9, 24.0, len(words), 256))
        stream.write(struct.pack("<256f", *height_table))
        for ordinal, word in enumerate(words):
            block_x, block_y = word >> 8, word & 0xFF
            stream.write(struct.pack("<BB", block_x, block_y))
            heights = bytes(
                ((block_x * 8 + x) * 9 + block_y * 8 + y) & 0xFF
                for x in range(9)
                for y in range(9)
            )
            stream.write(heights)
            terrain = [(1 + ordinal + index) & 0x1F for index in range(81)]
            stream.write(struct.pack("<81H", *terrain))

    resolution = 128
    index_bytes = bytearray(len(words) * 20)
    payloads: list[bytes] = []
    payload_offset = 14 + len(index_bytes)
    for ordinal, word in enumerate(words):
        entry = ordinal * 20
        struct.pack_into("<H", index_bytes, entry, word)
        if ordinal % 2 == 0:
            index_bytes[entry + 2] = 0
            index_bytes[entry + 4:entry + 8] = bytes((ordinal, ordinal + 1, 255, 0))
        else:
            raw = bytes((ordinal + index) & 0xFF for index in range(resolution * resolution * 4))
            payload = zlib.compress(raw, level=9)
            index_bytes[entry + 2] = 1
            struct.pack_into("<IQ", index_bytes, entry + 8, len(payload), payload_offset)
            payloads.append(payload)
            payload_offset += len(payload)
    with (output / "terrain_control.bin").open("wb") as stream:
        stream.write(struct.pack("<4sIHI", b"ACTC", 3, resolution, len(words)))
        stream.write(index_bytes)
        for payload in payloads:
            stream.write(payload)

    placement_words = (0x0000, 0x0101)
    table_bytes = bytearray(len(placement_words) * 14)
    records: list[bytes] = []
    record_offset = 12 + len(table_bytes)
    for ordinal, word in enumerate(placement_words):
        record = struct.pack(
            "<II8f", ordinal + 1, 0x02000001 + ordinal,
            24.0 + ordinal, 48.0 + ordinal, 2.0, 1.0, 0.0, 0.0, 0.0, 1.0)
        struct.pack_into("<HIQ", table_bytes, ordinal * 14, word, 1, record_offset)
        records.append(record)
        record_offset += len(record)
    with (output / "landblock_objects.bin").open("wb") as stream:
        stream.write(struct.pack("<4sII", b"ACPL", 2, len(placement_words)))
        stream.write(table_bytes)
        for record in records:
            stream.write(record)

    # Plan outlines (1/16 m units, counter-clockwise) of the two building models the
    # placements above use: a 12 m x 8 m rectangle and a 10 m-wide hexagon.
    footprints = (
        (0x02000001, ((-96, -64), (96, -64), (96, 64), (-96, 64))),
        (0x02000002, ((80, 0), (40, 69), (-40, 69), (-80, 0), (-40, -69), (40, -69))),
    )
    with (output / "building_footprints.bin").open("wb") as stream:
        stream.write(struct.pack("<4sII", b"ACMF", 1, len(footprints)))
        for model_id, vertices in footprints:
            stream.write(struct.pack("<IH", model_id, len(vertices)))
            for x, y in vertices:
                stream.write(struct.pack("<hh", x, y))


def generate(output: Path) -> None:
    write_sources(output)
    build_pack(output, output / "synthetic.acmap", output / "synthetic.identity.json")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    generate(args.output)
    print(args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
