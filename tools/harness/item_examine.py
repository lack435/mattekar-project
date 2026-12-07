"""The v117 appraisal tail, paired under the original detail seqlock."""
from dataclasses import dataclass
import struct

HEADER = struct.Struct("<6I3if2QdiI")
RECORD_SIZE = 1544


@dataclass(frozen=True)
class ItemExamine:
    present: int = 0
    truncated: int = 0
    special: int = 0
    unique_count: int = 0
    cleave_count: int = 0
    resistance_type: int = 0
    player_damage: float = 0.0
    total_xp: int = 0
    next_level_xp: int = 0
    cooldown_seconds: float = 0.0
    shared_cooldown: int = 0
    description: str = ""
    last_tinkered_by: str = ""
    imbued_by: str = ""
    slayer: str = ""
    requirement_names: tuple[str, ...] = ("", "", "", "")


def parse_examine(blob: bytes, identity: tuple[int, int, int]) -> ItemExamine:
    fields = HEADER.unpack_from(blob)
    if fields[:3] != identity:
        return ItemExamine()
    texts = []
    offset = HEADER.size
    for capacity in (1024, 64, 64, 64, 64, 64, 64, 64):
        texts.append(blob[offset:offset + capacity].split(b"\0", 1)[0].decode("ascii", "replace"))
        offset += capacity
    return ItemExamine(*fields[3:-1], *texts[:4], tuple(texts[4:]))


def pack_examine(record) -> bytes:
    value = record.examine
    truncated = value.truncated
    chunks = []
    texts = (value.description, value.last_tinkered_by, value.imbued_by, value.slayer,
             *value.requirement_names)
    for text, capacity, bit in zip(texts, (1024, 64, 64, 64, 64, 64, 64, 64),
                                   (1, 2, 4, 8, 256, 512, 1024, 2048)):
        encoded = text.encode("ascii", "replace")
        if len(encoded) >= capacity:
            truncated |= bit
        chunks.append(encoded[:capacity - 1].ljust(capacity, b"\0"))
    header = HEADER.pack(record.iid, record.player_epoch, record.detail_generation,
                         value.present, truncated, value.special, value.unique_count,
                         value.cleave_count, value.resistance_type, value.player_damage,
                         value.total_xp, value.next_level_xp, value.cooldown_seconds,
                         value.shared_cooldown, 0)
    return header + b"".join(chunks)
