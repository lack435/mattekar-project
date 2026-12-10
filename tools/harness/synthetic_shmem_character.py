"""Seed character, shortcut, and player-option shared-memory fixtures."""
from __future__ import annotations

import struct

try:
    from . import ac1_shmem as ac
except ImportError:  # direct script execution
    import ac1_shmem as ac


# Skill id -> skill credits to train it, for the untrained skills of the synthetic character.
_UNTRAINED_TRAIN_COSTS = {37: 4, 38: 6}

# Skill ids the 2015 client's skill table no longer has (the old weapon skills, Sling, Spellcraft, Awareness,
# Arms and Armor Repair): published unavailable, as the bridge and the native backend publish them.
_RETIRED_SKILLS = frozenset({1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13, 17, 25, 26})


def pack_character_snapshot(region, off: int) -> None:
    """Write the complete synthetic character snapshot (header, seq word 2, and records) at
    off; the UI gallery packs it into a scratch buffer and publishes it under its own seq."""
    # ADR 0018 P0 complete client-authored character snapshot. Static labels
    # remain outside shared memory; ids, values, classes, and exact costs use the
    # production v47 ABI, retained by the combined v48 layout.
    character_header = [
        2, 1,
        ac.AC_CHARACTER_SNAPSHOT_VALID | ac.AC_CHARACTER_SNAPSHOT_COMPLETE,
        0x50000001, 1, 1,
        1, 0,                 # generation
        5_000_000, 0,         # total XP
        1_250_000, 0,         # available XP
        42, 8,                # level, available skill credits
        ac.CHARACTER_PRIMARY_COUNT,
        ac.CHARACTER_VITAL_COUNT,
        ac.AC_CHARACTER_TARGET_SKILL_COUNT,
        1,                    # acquired augmentations
        0, 0,                 # valid, alphabetical fallback
    ] + [0] * 4
    struct.pack_into(
        "<24I", region, off, *character_header
    )
    primary_base = off + ac.CHARACTER_SNAPSHOT_HEADER_SIZE
    for index in range(ac.CHARACTER_PRIMARY_COUNT):
        value = 100 + index * 5
        fields = [
            index + 1, 1,
            ac.AC_CHARACTER_RECORD_VALID |
            ac.AC_CHARACTER_RECORD_CAN_RAISE_1 |
            ac.AC_CHARACTER_RECORD_CAN_RAISE_10,
            value, value + (10 if index == 4 else 0),
            value + (10 if index == 4 else 0),
            10_000 + index * 1000, 0,
            500 + index * 10, 0,
            6_000 + index * 100, 0,
        ]
        struct.pack_into(
            "<12I", region,
            primary_base + index * ac.CHARACTER_STAT_RECORD_SIZE,
            *fields,
        )
    vital_base = (
        primary_base +
        ac.CHARACTER_PRIMARY_COUNT * ac.CHARACTER_STAT_RECORD_SIZE
    )
    for index, vital_id in enumerate((1, 3, 5)):
        maximum = 150 + index * 20
        fields = [
            vital_id, 2,
            ac.AC_CHARACTER_RECORD_VALID |
            ac.AC_CHARACTER_RECORD_CAN_RAISE_1 |
            ac.AC_CHARACTER_RECORD_CAN_RAISE_10,
            maximum, maximum + 10, maximum - index * 7,
            12_000 + index * 2000, 0,
            600 + index * 10, 0,
            7_000 + index * 100, 0,
        ]
        struct.pack_into(
            "<12I", region,
            vital_base + index * ac.CHARACTER_STAT_RECORD_SIZE,
            *fields,
        )
    skills_base = (
        vital_base +
        ac.CHARACTER_VITAL_COUNT * ac.CHARACTER_STAT_RECORD_SIZE
    )
    for index in range(ac.AC_CHARACTER_TARGET_SKILL_COUNT):
        skill_id = index + 1
        # Two untrained skills the credits can train (the sheet's Train prompt): 4 and 6 credits.
        untrained_cost = _UNTRAINED_TRAIN_COSTS.get(skill_id)
        advancement_class = (
            ac.AC_CHARACTER_CLASS_UNAVAILABLE if skill_id in _RETIRED_SKILLS
            else ac.AC_CHARACTER_CLASS_SPECIALIZED if skill_id in (14, 33)
            else ac.AC_CHARACTER_CLASS_UNTRAINED if untrained_cost is not None
            else ac.AC_CHARACTER_CLASS_TRAINED if skill_id <= 38
            else ac.AC_CHARACTER_CLASS_UNAVAILABLE
        )
        flags = ac.AC_CHARACTER_RECORD_VALID
        train_cost = 0
        if advancement_class == ac.AC_CHARACTER_CLASS_UNAVAILABLE:
            flags |= ac.AC_CHARACTER_RECORD_UNAVAILABLE
        elif advancement_class == ac.AC_CHARACTER_CLASS_UNTRAINED:
            flags |= ac.AC_CHARACTER_RECORD_TRAINABLE
            train_cost = untrained_cost
        else:
            flags |= (
                ac.AC_CHARACTER_RECORD_CAN_RAISE_1 |
                ac.AC_CHARACTER_RECORD_CAN_RAISE_10
            )
        fields = [
            skill_id, flags, advancement_class, 0,
            50 + index, 50 + index, train_cost, 0,
            20_000 + index * 100, 0,
            750 + index * 5, 0,
            8_000 + index * 25, 0,
        ]
        struct.pack_into(
            "<14I", region,
            skills_base + index * ac.CHARACTER_SKILL_RECORD_SIZE,
            *fields,
        )
    augmentations_base = (
        skills_base +
        ac.CHARACTER_MAX_SKILLS * ac.CHARACTER_SKILL_RECORD_SIZE
    )
    struct.pack_into(
        "<3I", region, augmentations_base,
        13, 1,
        ac.AC_CHARACTER_AUGMENTATION_PRESENT |
        ac.AC_CHARACTER_AUGMENTATION_VALID,
    )


# v107 buff split (#1926): {id, flags, neutral, helpful, harmful} per stat, header 64 bytes.
_BUFF_SPLIT_RECORD = struct.Struct("<2I3i")
_BUFF_SPLIT_VALID = 1 << 0
_BUFF_SPLIT_RECORD_VALID = 1 << 0
_BUFF_SPLIT_RECORD_EXACT = 1 << 1
# The synthetic character's enchanted stats: Focus (effective = base + 10) is +12 helpful and
# -2 harmful, Health (+10) is helpful only, and skill 1 is harmful only (-4 below neutral).
SYNTHETIC_BUFF_SPLIT = {
    ("primary", 5): (120, 12, -2),
    ("vital", 1): (150, 10, 0),
    ("skill", 1): (54, 0, -4),
}


def pack_character_buff_split(region, off: int, player_iid: int = 0x50000001,
                              generation: int = 1, split=None, seq: int = 2) -> None:
    """Write the v107 AcCharacterBuffSplit tail (seq word 2) matching pack_character_snapshot:
    `split` maps (kind, id) -> (neutral, helpful, harmful); every other stat is unenchanted."""
    split = SYNTHETIC_BUFF_SPLIT if split is None else split
    region[off:off + 1528] = b"\0" * 1528
    struct.pack_into("<12I", region, off, seq, 1, _BUFF_SPLIT_VALID, player_iid, 1,
                     generation & 0xFFFFFFFF, generation >> 32, ac.CHARACTER_PRIMARY_COUNT,
                     ac.CHARACTER_VITAL_COUNT, ac.AC_CHARACTER_TARGET_SKILL_COUNT,
                     len(split), 0)

    def record(slot_off, kind, stat_id, effective):
        neutral, helpful, harmful = split.get((kind, stat_id), (effective, 0, 0))
        flags = _BUFF_SPLIT_RECORD_VALID
        if neutral + helpful + harmful == effective:
            flags |= _BUFF_SPLIT_RECORD_EXACT
        _BUFF_SPLIT_RECORD.pack_into(region, slot_off, stat_id, flags, neutral, helpful, harmful)

    size = _BUFF_SPLIT_RECORD.size
    for index in range(ac.CHARACTER_PRIMARY_COUNT):
        value = 100 + index * 5
        record(off + 64 + index * size, "primary", index + 1, value + (10 if index == 4 else 0))
    for index, vital_id in enumerate((1, 3, 5)):
        record(off + 64 + 6 * size + index * size, "vital", vital_id, 150 + index * 20 + 10)
    for index in range(ac.AC_CHARACTER_TARGET_SKILL_COUNT):
        record(off + 64 + 9 * size + index * size, "skill", index + 1, 50 + index)


def _initialize_character(region) -> None:
    pack_character_snapshot(region, ac.CHARACTER_SNAPSHOT_OFF)
    pack_character_buff_split(region, ac.BUFF_SPLIT_OFF)
    struct.pack_into(
        "<20I", region, ac.CHARACTER_MAILBOX_OFF,
        10, 10, 0, 1, 1, 1, 0x12345678, 0x01234567,
        1, 0, 0x50000001, 5, 14, 2, 100, 100,
        ac.AC_CHARACTER_DISPATCH_TERMINAL, 10, 1,
        ac.AC_CHARACTER_TERMINAL_SUCCEEDED,
    )
    struct.pack_into(
        "<8I", region, ac.CHARACTER_RESULT_CONTROL_OFF,
        2, 1, ac.AC_CHARACTER_RESULT_TERMINAL, 1, 1, 0, 0, 0,
    )
    struct.pack_into(
        "<24I", region, ac.CHARACTER_RESULT_OFF,
        1, 10, 0x12345678, 0x01234567, 1, 1, 1, 0,
        0x50000001, 5, 14, ac.AC_CHARACTER_TERMINAL_SUCCEEDED,
        0, 1, 100, 101, 2, 2, 1_250_000, 0, 1_249_000, 0, 8, 8,
    )


def _initialize_shortcuts(region, player_iid) -> None:
    shortcut_header = [
        2, 1, ac.ITEM_SHORTCUT_SNAPSHOT_SIZE,
        ac.AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
        ac.AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE,
        1, 1, player_iid, 1, 0,
        ac.ITEM_SHORTCUT_SLOT_COUNT, 3, 1, 0,
        0, 0, 0,
    ]
    struct.pack_into(
        "<16I", region, ac.ITEM_SHORTCUT_SNAPSHOT_OFF, *shortcut_header
    )
    for index in range(ac.ITEM_SHORTCUT_SLOT_COUNT):
        kind = ac.AC_ITEM_SHORTCUT_EMPTY
        object_iid = 0
        spell_id = 0
        flags = 0
        cooldown_id = 0
        cooldown_duration = 0.0
        cooldown_remaining = 0.0
        if index == 0:
            # Slot 0 is retail's first shortcut (key 1), an ordinary item slot (v132; #2585):
            # here the synthetic Pyreal coin stack.
            kind = ac.AC_ITEM_SHORTCUT_ITEM
            object_iid = 0x80000002
            flags = (
                ac.AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
                ac.AC_ITEM_SHORTCUT_FLAG_AVAILABLE
            )
        elif index == 1:
            kind = ac.AC_ITEM_SHORTCUT_ITEM
            object_iid = 0x80000001
            flags = (
                ac.AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
                ac.AC_ITEM_SHORTCUT_FLAG_AVAILABLE |
                ac.AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE
            )
            cooldown_id = 221
            cooldown_duration = 30.0
            cooldown_remaining = 12.5
        elif index == 2:
            kind = ac.AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL
            spell_id = 1234
            flags = ac.AC_ITEM_SHORTCUT_FLAG_OCCUPIED
        struct.pack_into(
            "<6I2f", region,
            ac.ITEM_SHORTCUT_SNAPSHOT_OFF + 64 +
            index * ac.ITEM_SHORTCUT_SLOT_SIZE,
            index, kind, object_iid, spell_id, flags, cooldown_id,
            cooldown_duration, cooldown_remaining,
        )
    # v135 (#2679): slot 1's group running, as the player's active item cooldowns every tile reads.
    struct.pack_into("<4I", region, ac.ITEM_COOLDOWNS_OFF, 2, ac.AC_ITEM_COOLDOWNS_VALID, player_iid, 1)
    struct.pack_into("<IffI", region, ac.ITEM_COOLDOWNS_OFF + 16, 221, 30.0, 12.5, 0)
    struct.pack_into(
        "<20I", region, ac.ITEM_SHORTCUT_MAILBOX_OFF,
        0, 0, 0, 1, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    )
    struct.pack_into(
        "<8I", region, ac.ITEM_SHORTCUT_RESULT_CONTROL_OFF,
        0, 1, ac.ITEM_SHORTCUT_RESULT_SIZE, 1, 0, 0, 0, 0,
    )


def _initialize_player_options(region, player_iid) -> None:
    supported = sum(1 << value for value in ac.AC_PLAYER_OPTION_SUPPORTED_IDS)
    values = (
        (1 << 0) | (1 << 2) | (1 << 6) | (1 << 8) |
        (1 << 10) | (1 << 13) | (1 << 14) | (1 << 15) |
        (1 << 20) | (1 << 21) | (1 << 25) | (1 << 27) |
        (1 << 35) | (1 << 36) | (1 << 37) | (1 << 42)
    )
    defaults = (
        (1 << 0) | (1 << 2) | (1 << 6) | (1 << 8) |
        (1 << 10) | (1 << 13) | (1 << 14) | (1 << 15) |
        (1 << 20) | (1 << 21) | (1 << 25) | (1 << 27) |
        (1 << 35) | (1 << 36) | (1 << 37) | (1 << 42)
    )
    struct.pack_into(
        "<20I", region, ac.PLAYER_OPTION_SNAPSHOT_OFF,
        2, 1, ac.PLAYER_OPTION_SNAPSHOT_SIZE,
        ac.AC_PLAYER_OPTION_SNAPSHOT_VALID |
        ac.AC_PLAYER_OPTION_SNAPSHOT_COMPLETE,
        1, 1, player_iid, 1, 0,
        supported & 0xFFFFFFFF, supported >> 32,
        values & 0xFFFFFFFF, values >> 32,
        defaults & 0xFFFFFFFF, defaults >> 32,
        1, 0, 0, 0, 0,
    )
    struct.pack_into(
        "<20I", region, ac.PLAYER_OPTION_MAILBOX_OFF,
        0, 0, 0, 1, 1, 1, player_iid,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    )
    struct.pack_into(
        "<8I", region, ac.PLAYER_OPTION_RESULT_CONTROL_OFF,
        0, 1, ac.PLAYER_OPTION_RESULT_SIZE, 1, 0, 0, 0, 0,
    )
