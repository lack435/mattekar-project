"""Read outdoor ACPL v2 instances without loading any authoring tools."""
import struct
from pathlib import Path


def scaled_placement_records(path: Path):
    """Yield landblock, placement id, model, position, rotation and scale."""
    data = path.read_bytes()
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACPL" or version != 2:
        raise ValueError(f"{path.name}: not an ACPL v2 placement export")
    for i in range(count):
        word, size, offset = struct.unpack_from("<HIQ", data, 12 + 14 * i)
        for j in range(size):
            record = struct.unpack_from("<II8f", data, offset + 40 * j)
            yield word, record[0], record[1], record[2:5], record[5:9], record[9]
