"""Character, shortcut, and player-option readers for BridgeMapping."""
from __future__ import annotations

import struct

try:  # package import (tools.harness.*)
    from tools.harness.ac1_shmem_constants import (
        AC_CHARACTER_AUGMENTATION_KNOWN_FLAGS,
        AC_CHARACTER_CLASS_SPECIALIZED,
        AC_CHARACTER_CLASS_TRAINED,
        AC_CHARACTER_CLASS_UNAVAILABLE,
        AC_CHARACTER_CLASS_UNTRAINED,
        AC_CHARACTER_DISPATCH_TERMINAL,
        AC_CHARACTER_RECORD_KNOWN_FLAGS,
        AC_CHARACTER_RESULT_KNOWN_FLAGS,
        AC_CHARACTER_RESULT_TERMINAL,
        AC_CHARACTER_SNAPSHOT_COMPLETE,
        AC_CHARACTER_SNAPSHOT_KNOWN_FLAGS,
        AC_CHARACTER_SNAPSHOT_VALID,
        AC_CHARACTER_SNAPSHOT_VITAE,
        AC_CHARACTER_TARGET_SKILL_COUNT,
        AC_CHARACTER_TERMINAL_INDETERMINATE,
        AC_CHARACTER_TERMINAL_SUCCEEDED,
        AC_ITEM_SHORTCUT_EMPTY,
        AC_ITEM_SHORTCUT_INVENTORY,
        AC_ITEM_SHORTCUT_ITEM,
        AC_ITEM_SHORTCUT_KNOWN_FLAGS,
        AC_ITEM_SHORTCUT_SNAPSHOT_KNOWN_FLAGS,
        AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL,
        AC_PLAYER_OPTION_RESULT_RECONCILED,
        AC_PLAYER_OPTION_RESULT_TERMINAL,
        AC_PLAYER_OPTION_SNAPSHOT_KNOWN_FLAGS,
        AC_PLAYER_OPTION_SUPPORTED_IDS,
        CHARACTER_AUGMENTATION_RECORD_SIZE,
        CHARACTER_MAILBOX_OFF,
        CHARACTER_MAX_AUGMENTATIONS,
        CHARACTER_MAX_SKILLS,
        CHARACTER_PRIMARY_COUNT,
        CHARACTER_RESULT_CONTROL_OFF,
        CHARACTER_RESULT_OFF,
        CHARACTER_SKILL_RECORD_SIZE,
        CHARACTER_SNAPSHOT_HEADER_SIZE,
        CHARACTER_SNAPSHOT_OFF,
        CHARACTER_STAT_RECORD_SIZE,
        CHARACTER_VITAL_COUNT,
        ITEM_SHORTCUT_SLOT_COUNT,
        ITEM_SHORTCUT_SLOT_SIZE,
        ITEM_SHORTCUT_SNAPSHOT_OFF,
        ITEM_SHORTCUT_SNAPSHOT_SIZE,
        PLAYER_OPTION_MAILBOX_OFF,
        PLAYER_OPTION_RESULT_CONTROL_OFF,
        PLAYER_OPTION_RESULT_SIZE,
        PLAYER_OPTION_SNAPSHOT_OFF,
        PLAYER_OPTION_SNAPSHOT_SIZE,
    )
    from tools.harness.ac1_shmem_model import (
        CharacterAugmentation,
        CharacterOperationResult,
        CharacterSkill,
        CharacterSnapshot,
        CharacterStat,
        HarnessPreconditionError,
        ItemShortcutSlot,
        ItemShortcutSnapshot,
        PlayerOptionOperationStatus,
        PlayerOptionSnapshot,
    )
except ImportError:  # pragma: no cover - flat/script import
    from ac1_shmem_constants import (
        AC_CHARACTER_AUGMENTATION_KNOWN_FLAGS,
        AC_CHARACTER_CLASS_SPECIALIZED,
        AC_CHARACTER_CLASS_TRAINED,
        AC_CHARACTER_CLASS_UNAVAILABLE,
        AC_CHARACTER_CLASS_UNTRAINED,
        AC_CHARACTER_DISPATCH_TERMINAL,
        AC_CHARACTER_RECORD_KNOWN_FLAGS,
        AC_CHARACTER_RESULT_KNOWN_FLAGS,
        AC_CHARACTER_RESULT_TERMINAL,
        AC_CHARACTER_SNAPSHOT_COMPLETE,
        AC_CHARACTER_SNAPSHOT_KNOWN_FLAGS,
        AC_CHARACTER_SNAPSHOT_VALID,
        AC_CHARACTER_SNAPSHOT_VITAE,
        AC_CHARACTER_TARGET_SKILL_COUNT,
        AC_CHARACTER_TERMINAL_INDETERMINATE,
        AC_CHARACTER_TERMINAL_SUCCEEDED,
        AC_ITEM_SHORTCUT_EMPTY,
        AC_ITEM_SHORTCUT_INVENTORY,
        AC_ITEM_SHORTCUT_ITEM,
        AC_ITEM_SHORTCUT_KNOWN_FLAGS,
        AC_ITEM_SHORTCUT_SNAPSHOT_KNOWN_FLAGS,
        AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL,
        AC_PLAYER_OPTION_RESULT_RECONCILED,
        AC_PLAYER_OPTION_RESULT_TERMINAL,
        AC_PLAYER_OPTION_SNAPSHOT_KNOWN_FLAGS,
        AC_PLAYER_OPTION_SUPPORTED_IDS,
        CHARACTER_AUGMENTATION_RECORD_SIZE,
        CHARACTER_MAILBOX_OFF,
        CHARACTER_MAX_AUGMENTATIONS,
        CHARACTER_MAX_SKILLS,
        CHARACTER_PRIMARY_COUNT,
        CHARACTER_RESULT_CONTROL_OFF,
        CHARACTER_RESULT_OFF,
        CHARACTER_SKILL_RECORD_SIZE,
        CHARACTER_SNAPSHOT_HEADER_SIZE,
        CHARACTER_SNAPSHOT_OFF,
        CHARACTER_STAT_RECORD_SIZE,
        CHARACTER_VITAL_COUNT,
        ITEM_SHORTCUT_SLOT_COUNT,
        ITEM_SHORTCUT_SLOT_SIZE,
        ITEM_SHORTCUT_SNAPSHOT_OFF,
        ITEM_SHORTCUT_SNAPSHOT_SIZE,
        PLAYER_OPTION_MAILBOX_OFF,
        PLAYER_OPTION_RESULT_CONTROL_OFF,
        PLAYER_OPTION_RESULT_SIZE,
        PLAYER_OPTION_SNAPSHOT_OFF,
        PLAYER_OPTION_SNAPSHOT_SIZE,
    )
    from ac1_shmem_model import (
        CharacterAugmentation,
        CharacterOperationResult,
        CharacterSkill,
        CharacterSnapshot,
        CharacterStat,
        HarnessPreconditionError,
        ItemShortcutSlot,
        ItemShortcutSnapshot,
        PlayerOptionOperationStatus,
        PlayerOptionSnapshot,
    )


class _CharacterReaders:
    def read_character(self, retries: int = 8) -> CharacterSnapshot:
        self.require_contract()
        for _ in range(retries):
            header_blob = bytes(
                self.mm[
                    CHARACTER_SNAPSHOT_OFF:
                    CHARACTER_SNAPSHOT_OFF + CHARACTER_SNAPSHOT_HEADER_SIZE
                ]
            )
            header = struct.unpack_from("<24I", header_blob)
            seq0 = header[0]
            if not seq0 or seq0 & 1:
                continue
            if header[1] != 1:
                raise HarnessPreconditionError(
                    f"character snapshot schema {header[1]} is unsupported"
                )
            flags = header[2]
            if flags & ~AC_CHARACTER_SNAPSHOT_KNOWN_FLAGS:
                raise HarnessPreconditionError("character snapshot has unknown flags")
            primary_count, vital_count, skill_count, augmentation_count = header[14:18]
            if primary_count > CHARACTER_PRIMARY_COUNT:
                raise HarnessPreconditionError(
                    f"character primary count {primary_count} exceeds "
                    f"{CHARACTER_PRIMARY_COUNT}"
                )
            if vital_count > CHARACTER_VITAL_COUNT:
                raise HarnessPreconditionError(
                    f"character vital count {vital_count} exceeds "
                    f"{CHARACTER_VITAL_COUNT}"
                )
            if skill_count > CHARACTER_MAX_SKILLS:
                raise HarnessPreconditionError(
                    f"character skill count {skill_count} exceeds "
                    f"{CHARACTER_MAX_SKILLS}"
                )
            if augmentation_count > CHARACTER_MAX_AUGMENTATIONS:
                raise HarnessPreconditionError(
                    f"character augmentation count {augmentation_count} exceeds "
                    f"{CHARACTER_MAX_AUGMENTATIONS}"
                )
            required = AC_CHARACTER_SNAPSHOT_VALID | AC_CHARACTER_SNAPSHOT_COMPLETE
            if flags & required:
                if (flags & required) != required:
                    raise HarnessPreconditionError(
                        "character snapshot is valid but incomplete"
                    )
                if (primary_count, vital_count, skill_count) != (
                    CHARACTER_PRIMARY_COUNT,
                    CHARACTER_VITAL_COUNT,
                    AC_CHARACTER_TARGET_SKILL_COUNT,
                ):
                    raise HarnessPreconditionError(
                        "complete character snapshot has contradictory core counts"
                    )
                if header[18] != 0:
                    raise HarnessPreconditionError(
                        "complete character snapshot has an invalid reason"
                    )
            if header[23]:
                raise HarnessPreconditionError(
                    "character snapshot reserved header words are nonzero"
                )
            # v148 (#3311): words 20-22 are the vitae, its pool and its threshold, only with the flag.
            vitae = struct.unpack_from("<f", header_blob, 80)[0]
            has_vitae = bool(flags & AC_CHARACTER_SNAPSHOT_VITAE)
            if not has_vitae and any(header[20:23]):
                raise HarnessPreconditionError(
                    "character snapshot has vitae words without its flag"
                )
            if has_vitae and not 0.0 < vitae < 1.0:
                raise HarnessPreconditionError(
                    f"character snapshot vitae {vitae} is not a penalty"
                )

            primaries_off = CHARACTER_SNAPSHOT_OFF + CHARACTER_SNAPSHOT_HEADER_SIZE
            vitals_off = (
                primaries_off +
                CHARACTER_PRIMARY_COUNT * CHARACTER_STAT_RECORD_SIZE
            )
            skills_off = (
                vitals_off +
                CHARACTER_VITAL_COUNT * CHARACTER_STAT_RECORD_SIZE
            )
            augmentations_off = (
                skills_off +
                CHARACTER_MAX_SKILLS * CHARACTER_SKILL_RECORD_SIZE
            )
            primaries_blob = bytes(
                self.mm[
                    primaries_off:
                    primaries_off + primary_count * CHARACTER_STAT_RECORD_SIZE
                ]
            )
            vitals_blob = bytes(
                self.mm[
                    vitals_off:
                    vitals_off + vital_count * CHARACTER_STAT_RECORD_SIZE
                ]
            )
            skills_blob = bytes(
                self.mm[
                    skills_off:
                    skills_off + skill_count * CHARACTER_SKILL_RECORD_SIZE
                ]
            )
            augmentations_blob = bytes(
                self.mm[
                    augmentations_off:
                    augmentations_off +
                    augmentation_count * CHARACTER_AUGMENTATION_RECORD_SIZE
                ]
            )
            seq1 = struct.unpack_from("<I", self.mm, CHARACTER_SNAPSHOT_OFF)[0]
            if seq1 != seq0:
                continue

            def parse_stat(blob: bytes, index: int) -> CharacterStat:
                values = struct.unpack_from(
                    "<12I", blob, index * CHARACTER_STAT_RECORD_SIZE
                )
                if values[2] & ~AC_CHARACTER_RECORD_KNOWN_FLAGS:
                    raise HarnessPreconditionError(
                        f"character stat {values[0]} has unknown flags"
                    )
                return CharacterStat(
                    *values[:6],
                    values[6] | values[7] << 32,
                    values[8] | values[9] << 32,
                    values[10] | values[11] << 32,
                )

            primaries = tuple(
                parse_stat(primaries_blob, index)
                for index in range(primary_count)
            )
            vitals = tuple(
                parse_stat(vitals_blob, index)
                for index in range(vital_count)
            )
            skills = []
            for index in range(skill_count):
                values = struct.unpack_from(
                    "<14I", skills_blob, index * CHARACTER_SKILL_RECORD_SIZE
                )
                if values[1] & ~AC_CHARACTER_RECORD_KNOWN_FLAGS:
                    raise HarnessPreconditionError(
                        f"character skill {values[0]} has unknown flags"
                    )
                if values[2] not in (
                    AC_CHARACTER_CLASS_UNAVAILABLE,
                    AC_CHARACTER_CLASS_UNTRAINED,
                    AC_CHARACTER_CLASS_TRAINED,
                    AC_CHARACTER_CLASS_SPECIALIZED,
                ):
                    raise HarnessPreconditionError(
                        f"character skill {values[0]} has unsupported class {values[2]}"
                    )
                if values[7] != 0:
                    raise HarnessPreconditionError(
                        f"character skill {values[0]} reserved word is nonzero"
                    )
                skills.append(CharacterSkill(
                    *values[:7],
                    values[8] | values[9] << 32,
                    values[10] | values[11] << 32,
                    values[12] | values[13] << 32,
                ))
            augmentations = []
            for index in range(augmentation_count):
                values = struct.unpack_from(
                    "<3I", augmentations_blob,
                    index * CHARACTER_AUGMENTATION_RECORD_SIZE,
                )
                if values[2] & ~AC_CHARACTER_AUGMENTATION_KNOWN_FLAGS:
                    raise HarnessPreconditionError(
                        f"character augmentation {values[0]} has unknown flags"
                    )
                augmentations.append(CharacterAugmentation(*values))

            if len({entry.id for entry in primaries}) != len(primaries):
                raise HarnessPreconditionError("duplicate character primary id")
            if len({entry.id for entry in vitals}) != len(vitals):
                raise HarnessPreconditionError("duplicate character vital id")
            if len({entry.id for entry in skills}) != len(skills):
                raise HarnessPreconditionError("duplicate character skill id")
            if len({entry.catalog_id for entry in augmentations}) != len(augmentations):
                raise HarnessPreconditionError("duplicate character augmentation id")
            if flags & AC_CHARACTER_SNAPSHOT_VALID:
                if {entry.id for entry in primaries} != set(range(1, 7)):
                    raise HarnessPreconditionError(
                        "character primary ids are incomplete"
                    )
                if {entry.id for entry in vitals} != {1, 3, 5}:
                    raise HarnessPreconditionError(
                        "character vital ids are incomplete"
                    )

            return CharacterSnapshot(
                seq0,
                header[1],
                flags,
                header[3],
                header[4],
                header[5],
                header[6] | header[7] << 32,
                header[8] | header[9] << 32,
                header[10] | header[11] << 32,
                header[12],
                header[13],
                header[18],
                header[19],
                primaries,
                vitals,
                tuple(skills),
                tuple(augmentations),
                vitae if has_vitae else 1.0,
                header[21],
                header[22],
            )
        raise HarnessPreconditionError(
            f"could not acquire a consistent character snapshot after {retries} retries"
        )

    def read_character_result(
        self, retries: int = 8, *, acknowledge: bool = False
    ) -> CharacterOperationResult | None:
        self.require_contract()
        for _ in range(retries):
            control = struct.unpack_from(
                "<8I", self.mm, CHARACTER_RESULT_CONTROL_OFF
            )
            seq0, schema, flags, _, published_seq = control[:5]
            if seq0 == 0:
                return None
            if seq0 & 1:
                continue
            if schema != 1:
                raise HarnessPreconditionError(
                    f"character result schema {schema} is unsupported"
                )
            if flags & ~AC_CHARACTER_RESULT_KNOWN_FLAGS:
                raise HarnessPreconditionError(
                    "character result has unknown flags"
                )
            if (flags & AC_CHARACTER_RESULT_TERMINAL) == 0:
                raise HarnessPreconditionError(
                    "character result is not terminal"
                )
            if any(control[5:8]):
                raise HarnessPreconditionError(
                    "character result control reserved words are nonzero"
                )
            values = struct.unpack_from(
                "<24I", self.mm, CHARACTER_RESULT_OFF
            )
            seq1 = struct.unpack_from(
                "<I", self.mm, CHARACTER_RESULT_CONTROL_OFF
            )[0]
            if seq1 != seq0:
                continue
            if not published_seq or values[0] != published_seq:
                raise HarnessPreconditionError(
                    "character result publication sequence is inconsistent"
                )
            if values[1] == 0 or (values[2] == 0 and values[3] == 0):
                raise HarnessPreconditionError(
                    "character result request identity is missing"
                )
            if not (
                AC_CHARACTER_TERMINAL_SUCCEEDED <= values[11] <=
                AC_CHARACTER_TERMINAL_INDETERMINATE
            ):
                raise HarnessPreconditionError(
                    "character result terminal state is unsupported"
                )
            if acknowledge:
                if self.input_mutex is None:
                    raise HarnessPreconditionError(
                        "character result acknowledgement requires write ownership"
                    )
                mailbox = struct.unpack_from(
                    "<20I", self.mm, CHARACTER_MAILBOX_OFF
                )
                terminal_matches = (
                    mailbox[3] == 1 and
                    mailbox[1] == values[1] and
                    mailbox[6] == values[2] and
                    mailbox[7] == values[3] and
                    mailbox[16] == AC_CHARACTER_DISPATCH_TERMINAL and
                    mailbox[17] == values[1] and
                    mailbox[18] == values[0] and
                    mailbox[19] == values[11]
                )
                already_acknowledged = (
                    mailbox[3] == 1 and
                    mailbox[1] == values[1] and
                    mailbox[2] == values[0]
                )
                if not terminal_matches and not already_acknowledged:
                    raise HarnessPreconditionError(
                        "character result mailbox identity is inconsistent"
                    )
                if terminal_matches:
                    struct.pack_into(
                        "<I", self.mm, CHARACTER_MAILBOX_OFF + 8, values[0]
                    )
            return CharacterOperationResult(
                values[0],
                values[1],
                values[2] | values[3] << 32,
                values[4],
                values[5],
                values[6] | values[7] << 32,
                *values[8:18],
                values[18] | values[19] << 32,
                values[20] | values[21] << 32,
                values[22],
                values[23],
                flags,
            )
        raise HarnessPreconditionError(
            f"could not acquire a consistent character result after {retries} retries"
        )

    def read_item_shortcuts(
        self, retries: int = 8
    ) -> ItemShortcutSnapshot:
        self.require_contract()
        for _ in range(retries):
            header_blob = bytes(
                self.mm[
                    ITEM_SHORTCUT_SNAPSHOT_OFF:
                    ITEM_SHORTCUT_SNAPSHOT_OFF + 64
                ]
            )
            header = struct.unpack_from("<16I", header_blob)
            seq0 = header[0]
            if not seq0 or seq0 & 1:
                continue
            if header[1] != 1:
                raise HarnessPreconditionError(
                    f"item shortcut schema {header[1]} is unsupported"
                )
            if header[2] != ITEM_SHORTCUT_SNAPSHOT_SIZE:
                raise HarnessPreconditionError(
                    f"item shortcut snapshot size {header[2]} is unsupported"
                )
            if header[3] & ~AC_ITEM_SHORTCUT_SNAPSHOT_KNOWN_FLAGS:
                raise HarnessPreconditionError(
                    "item shortcut snapshot has unknown flags"
                )
            if header[9] != ITEM_SHORTCUT_SLOT_COUNT:
                raise HarnessPreconditionError(
                    f"item shortcut slot count {header[9]} != "
                    f"required {ITEM_SHORTCUT_SLOT_COUNT}"
                )
            if any(header[13:16]):
                raise HarnessPreconditionError(
                    "item shortcut snapshot reserved words are nonzero"
                )
            slots_blob = bytes(
                self.mm[
                    ITEM_SHORTCUT_SNAPSHOT_OFF + 64:
                    ITEM_SHORTCUT_SNAPSHOT_OFF + ITEM_SHORTCUT_SNAPSHOT_SIZE
                ]
            )
            seq1 = struct.unpack_from(
                "<I", self.mm, ITEM_SHORTCUT_SNAPSHOT_OFF
            )[0]
            if seq1 != seq0:
                continue
            slots = []
            for index in range(header[9]):
                values = struct.unpack_from(
                    "<6I2f", slots_blob, index * ITEM_SHORTCUT_SLOT_SIZE
                )
                if values[0] != index:
                    raise HarnessPreconditionError(
                        f"item shortcut slot index {values[0]} != {index}"
                    )
                if values[1] not in (
                    AC_ITEM_SHORTCUT_EMPTY,
                    AC_ITEM_SHORTCUT_INVENTORY,
                    AC_ITEM_SHORTCUT_ITEM,
                    AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL,
                ):
                    raise HarnessPreconditionError(
                        f"item shortcut {index} has unsupported kind {values[1]}"
                    )
                if values[4] & ~AC_ITEM_SHORTCUT_KNOWN_FLAGS:
                    raise HarnessPreconditionError(
                        f"item shortcut {index} has unknown flags"
                    )
                slots.append(ItemShortcutSlot(*values))
            occupied = sum(slot.occupied for slot in slots)
            if occupied != header[10]:
                raise HarnessPreconditionError(
                    "item shortcut occupied count is inconsistent"
                )
            return ItemShortcutSnapshot(
                seq0,
                header[1],
                header[3],
                header[4],
                header[5],
                header[6],
                header[7] | header[8] << 32,
                header[11] | header[12] << 32,
                header[9],
                header[10],
                tuple(slots),
            )
        raise HarnessPreconditionError(
            f"could not acquire a consistent item shortcut snapshot "
            f"after {retries} retries"
        )

    def read_player_options(
        self, retries: int = 8
    ) -> PlayerOptionSnapshot:
        self.require_contract()
        expected_supported = sum(1 << value for value in AC_PLAYER_OPTION_SUPPORTED_IDS)
        for _ in range(retries):
            header = struct.unpack_from(
                "<20I", self.mm, PLAYER_OPTION_SNAPSHOT_OFF
            )
            seq0 = header[0]
            if not seq0 or seq0 & 1:
                continue
            if struct.unpack_from(
                "<I", self.mm, PLAYER_OPTION_SNAPSHOT_OFF
            )[0] != seq0:
                continue
            if header[1] != 1 or header[2] != PLAYER_OPTION_SNAPSHOT_SIZE:
                raise HarnessPreconditionError(
                    "player option snapshot contract is unsupported"
                )
            if header[3] & ~AC_PLAYER_OPTION_SNAPSHOT_KNOWN_FLAGS:
                raise HarnessPreconditionError(
                    "player option snapshot has unknown flags"
                )
            supported = header[9] | header[10] << 32
            if supported != expected_supported:
                raise HarnessPreconditionError(
                    f"player option allowlist 0x{supported:016X} is unsupported"
                )
            if header[12] & 0xFFE00000 or header[14] & 0xFFE00000:
                raise HarnessPreconditionError(
                    "player option snapshot sets bits outside the 53-entry extent"
                )
            if any(header[17:20]):
                raise HarnessPreconditionError(
                    "player option snapshot reserved words are nonzero"
                )
            snapshot = PlayerOptionSnapshot(
                seq0, header[1], header[3], header[4], header[5], header[6],
                header[7] | header[8] << 32,
                supported,
                header[11] | header[12] << 32,
                header[13] | header[14] << 32,
                header[15] | header[16] << 32,
            )
            if snapshot.valid and (
                not snapshot.bridge_epoch or not snapshot.player_epoch or
                not snapshot.player_iid or not snapshot.generation
            ):
                raise HarnessPreconditionError(
                    "valid player option snapshot has incomplete identity"
                )
            return snapshot
        raise HarnessPreconditionError(
            f"could not acquire a consistent player option snapshot "
            f"after {retries} retries"
        )

    def read_player_option_status(self) -> PlayerOptionOperationStatus:
        self.require_contract()
        for _ in range(8):
            mailbox = struct.unpack_from(
                "<20I", self.mm, PLAYER_OPTION_MAILBOX_OFF
            )
            control = struct.unpack_from(
                "<8I", self.mm, PLAYER_OPTION_RESULT_CONTROL_OFF
            )
            if control[0] & 1:
                continue
            if (
                mailbox != struct.unpack_from(
                    "<20I", self.mm, PLAYER_OPTION_MAILBOX_OFF
                ) or
                control != struct.unpack_from(
                    "<8I", self.mm, PLAYER_OPTION_RESULT_CONTROL_OFF
                )
            ):
                continue
            if (
                mailbox[3] != 1 or mailbox[12] > 1 or
                mailbox[13] > 3 or mailbox[16] > 4 or
                mailbox[17] > 11 or any(mailbox[18:20]) or
                control[1] != 1 or
                control[2] != PLAYER_OPTION_RESULT_SIZE or
                control[5] & ~(
                    AC_PLAYER_OPTION_RESULT_TERMINAL |
                    AC_PLAYER_OPTION_RESULT_RECONCILED
                ) or any(control[6:8])
            ):
                raise HarnessPreconditionError(
                    "player option operation contract is unsupported"
                )
            return PlayerOptionOperationStatus(
                mailbox[0], mailbox[1], mailbox[2],
                mailbox[7] | mailbox[8] << 32,
                mailbox[9] | mailbox[10] << 32,
                mailbox[11], bool(mailbox[12]), mailbox[13],
                mailbox[14], mailbox[15], mailbox[16], mailbox[17],
                control[4], control[5],
            )
        raise HarnessPreconditionError(
            "could not acquire stable player option operation status"
        )
