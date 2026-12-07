"""Character, item-shortcut, and player-option shared-memory value types."""
from __future__ import annotations

from dataclasses import dataclass

try:  # package import (tools.harness.*)
    from tools.harness.ac1_shmem_constants import (
        AC_CHARACTER_SNAPSHOT_COMPLETE,
        AC_CHARACTER_SNAPSHOT_VALID,
        AC_ITEM_SHORTCUT_FLAG_AVAILABLE,
        AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE,
        AC_ITEM_SHORTCUT_FLAG_OCCUPIED,
        AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE,
        AC_ITEM_SHORTCUT_SNAPSHOT_VALID,
        AC_PLAYER_OPTION_COUNT,
        AC_PLAYER_OPTION_SNAPSHOT_COMPLETE,
        AC_PLAYER_OPTION_SNAPSHOT_VALID,
    )
except ImportError:  # pragma: no cover - flat/script import
    from ac1_shmem_constants import (
        AC_CHARACTER_SNAPSHOT_COMPLETE,
        AC_CHARACTER_SNAPSHOT_VALID,
        AC_ITEM_SHORTCUT_FLAG_AVAILABLE,
        AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE,
        AC_ITEM_SHORTCUT_FLAG_OCCUPIED,
        AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE,
        AC_ITEM_SHORTCUT_SNAPSHOT_VALID,
        AC_PLAYER_OPTION_COUNT,
        AC_PLAYER_OPTION_SNAPSHOT_COMPLETE,
        AC_PLAYER_OPTION_SNAPSHOT_VALID,
    )


@dataclass(frozen=True)
class CharacterStat:
    id: int
    kind: int
    flags: int
    base_value: int
    effective_value: int
    current_value: int
    invested_xp: int
    cost_to_raise_1: int
    cost_to_raise_10: int


@dataclass(frozen=True)
class CharacterSkill:
    id: int
    flags: int
    advancement_class: int
    display_order: int
    base_value: int
    effective_value: int
    train_credit_cost: int
    invested_xp: int
    cost_to_raise_1: int
    cost_to_raise_10: int


@dataclass(frozen=True)
class CharacterAugmentation:
    catalog_id: int
    rank: int
    flags: int


@dataclass(frozen=True)
class CharacterSnapshot:
    seq: int
    schema: int
    flags: int
    player_iid: int
    bridge_epoch: int
    player_epoch: int
    generation: int
    total_xp: int
    available_xp: int
    level: int
    available_skill_credits: int
    invalid_reason: int
    ordering_flags: int
    primaries: tuple[CharacterStat, ...]
    vitals: tuple[CharacterStat, ...]
    skills: tuple[CharacterSkill, ...]
    augmentations: tuple[CharacterAugmentation, ...]
    # v148 (#3311): the vitae multiplier (1.0 without a penalty), its XP pool and the pool that
    # returns the next 1%.
    vitae: float = 1.0
    vitae_cp_pool: int = 0
    vitae_cp_threshold: int = 0

    @property
    def valid(self) -> bool:
        required = AC_CHARACTER_SNAPSHOT_VALID | AC_CHARACTER_SNAPSHOT_COMPLETE
        return (self.flags & required) == required


@dataclass(frozen=True)
class CharacterOperationResult:
    published_seq: int
    request_seq: int
    request_id: int
    submitted_bridge_epoch: int
    submitted_player_epoch: int
    observed_generation: int
    player_iid: int
    operation: int
    target_id: int
    terminal_state: int
    error_code: int
    native_result: int
    before_value: int
    after_value: int
    before_advancement_class: int
    after_advancement_class: int
    before_available_xp: int
    after_available_xp: int
    before_available_skill_credits: int
    after_available_skill_credits: int
    flags: int


@dataclass(frozen=True)
class ItemShortcutSlot:
    index: int
    kind: int
    object_iid: int
    spell_id: int
    flags: int
    cooldown_id: int
    cooldown_duration: float
    cooldown_remaining: float

    @property
    def occupied(self) -> bool:
        return bool(self.flags & AC_ITEM_SHORTCUT_FLAG_OCCUPIED)

    @property
    def available(self) -> bool:
        return bool(self.flags & AC_ITEM_SHORTCUT_FLAG_AVAILABLE)

    @property
    def cooldown_active(self) -> bool:
        return bool(self.flags & AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE)


@dataclass(frozen=True)
class ItemShortcutSnapshot:
    seq: int
    schema: int
    flags: int
    bridge_epoch: int
    player_epoch: int
    player_iid: int
    generation: int
    observed_frame: int
    slot_count: int
    occupied_count: int
    slots: tuple[ItemShortcutSlot, ...]

    @property
    def valid(self) -> bool:
        required = (
            AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
            AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE
        )
        return (self.flags & required) == required


@dataclass(frozen=True)
class PlayerOptionSnapshot:
    seq: int
    schema: int
    flags: int
    bridge_epoch: int
    player_epoch: int
    player_iid: int
    generation: int
    supported_bits: int
    value_bits: int
    default_bits: int
    observed_frame: int

    @property
    def valid(self) -> bool:
        required = (
            AC_PLAYER_OPTION_SNAPSHOT_VALID |
            AC_PLAYER_OPTION_SNAPSHOT_COMPLETE
        )
        return (self.flags & required) == required

    def supported(self, option_id: int) -> bool:
        return 0 <= option_id < AC_PLAYER_OPTION_COUNT and bool(
            self.supported_bits & (1 << option_id)
        )

    def native_value(self, option_id: int) -> bool:
        return 0 <= option_id < AC_PLAYER_OPTION_COUNT and bool(
            self.value_bits & (1 << option_id)
        )

    def native_default(self, option_id: int) -> bool:
        return 0 <= option_id < AC_PLAYER_OPTION_COUNT and bool(
            self.default_bits & (1 << option_id)
        )


@dataclass(frozen=True)
class PlayerOptionOperationStatus:
    publish_seq: int
    accepted_seq: int
    terminal_ack_seq: int
    request_id: int
    expected_generation: int
    option_id: int
    desired_value: bool
    dispatch_state: int
    terminal_request_seq: int
    terminal_result_seq: int
    terminal_state: int
    error_code: int
    result_publish_seq: int
    result_flags: int
