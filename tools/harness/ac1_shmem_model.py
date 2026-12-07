"""ac1_shmem journal dataclasses plus the fresh-frame / legacy-input / seed helpers."""
from __future__ import annotations

import os as _os
import sys as _sys
_HERE = _os.path.dirname(_os.path.abspath(__file__))
if _HERE not in _sys.path:
    _sys.path.insert(0, _HERE)

try:  # package import (tools.harness.*)
    from tools.harness.item_examine import ItemExamine
    from tools.harness.ac1_shmem_character_model import (
        CharacterStat,
        CharacterSkill,
        CharacterAugmentation,
        CharacterSnapshot,
        CharacterOperationResult,
        ItemShortcutSlot,
        ItemShortcutSnapshot,
        PlayerOptionSnapshot,
        PlayerOptionOperationStatus,
    )
    from tools.harness.ac1_shmem_constants import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_constants import (  # noqa: F401
        _AC_LEGACY_INPUT_RESULT_FLAG_KNOWN, _FRESH_REASON_NAMES, _LEGACY_EVENTS_OFF, _LEGACY_RESULTS_OFF, _WM_MOUSEMOVE,
    )
except ImportError:  # pragma: no cover - flat/script import
    from item_examine import ItemExamine
    from ac1_shmem_character_model import (
        CharacterStat,
        CharacterSkill,
        CharacterAugmentation,
        CharacterSnapshot,
        CharacterOperationResult,
        ItemShortcutSlot,
        ItemShortcutSnapshot,
        PlayerOptionSnapshot,
        PlayerOptionOperationStatus,
    )
    from ac1_shmem_constants import *  # noqa: F401,F403
    from ac1_shmem_constants import (  # noqa: F401
        _AC_LEGACY_INPUT_RESULT_FLAG_KNOWN, _FRESH_REASON_NAMES, _LEGACY_EVENTS_OFF, _LEGACY_RESULTS_OFF, _WM_MOUSEMOVE,
    )


class HarnessPreconditionError(RuntimeError):
    """The requested harness cannot run safely in the current environment."""


@dataclass(frozen=True)
class Control:
    magic: int
    version: int
    active_buffer: int
    writer_pid: int
    max_objects: int
    status: int
    section_name: str


@dataclass(frozen=True)
class Camera:
    origin: tuple[float, float, float]
    rotation: tuple[float, float, float, float]
    fov: float
    mode: int
    cell_id: int


@dataclass(frozen=True)
class Lighting:
    game_time: float
    sun_dir: tuple[float, float, float]
    sun_color: int
    ambient_color: int
    flags: int
    ambient_level: float
    ambient_source_color: int


@dataclass(frozen=True)
class FrameHeader:
    seq: int
    object_count: int
    player_object_id: int
    flags: int
    frame_index: int
    override_count: int
    part_swap_count: int
    pal_shift_count: int
    palette_count: int
    camera: Camera
    lighting: Lighting
    stale: bool = False

    @property
    def in_world(self) -> bool:
        return bool(self.flags & AC_FRAME_IN_WORLD)


@dataclass(frozen=True)
class AcObject:
    object_id: int
    flags: int
    setup_id: int
    cell_id: int
    origin: tuple[float, float, float]
    rotation: tuple[float, float, float, float]
    velocity: tuple[float, float, float]
    anim_state: int
    scale: float
    anim_speed: float
    action_seq: int
    placement_id: int
    aux_cmds: int
    side_speed: float
    turn_speed: float
    # v39 optional authoritative cursor. Defaults keep hand-built test objects and
    # older fixture records source-compatible while absence remains explicit.
    playback_anim_id: int = 0
    playback_frame: float = 0.0
    playback_framerate: float = 0.0
    playback_low_frame: int = 0
    playback_high_frame: int = 0
    playback_seq: int = 0
    playback_flags: int = 0
    item_material_type: int = 0
    material_flags: int = 0
    weenie_class_id: int = 0

    @property
    def placed(self) -> bool:
        return self.cell_id != 0

    @property
    def visible(self) -> bool:
        return bool(self.flags & AC_OBJ_VISIBLE) and not bool(self.flags & AC_OBJ_NODRAW)

    @property
    def is_player(self) -> bool:
        return bool(self.flags & AC_OBJ_PLAYER)

    @property
    def is_creature(self) -> bool:
        return bool(self.flags & AC_OBJ_CREATURE)

    def distance2_to(self, other: "AcObject") -> float:
        return sum((a - b) ** 2 for a, b in zip(self.origin, other.origin))


@dataclass(frozen=True)
class TextureOverride:
    object_id: int
    old_tex: int
    new_tex: int


@dataclass(frozen=True)
class PartSwap:
    object_id: int
    part_index: int
    gfx_did: int
    source_item_id: int = 0
    source_material_type: int = 0
    source_flags: int = 0


@dataclass(frozen=True)
class PalShift:
    object_id: int
    part_index: int
    palette_index: int


@dataclass(frozen=True)
class Palette:
    base_did: int
    colors: tuple[int, ...]


@dataclass(frozen=True)
class RadarContact:
    object_id: int
    shape: int
    radar_behavior: int
    flags: int
    relative: tuple[float, float, float]
    color_rgba: tuple[float, float, float, float]
    name: str

    @property
    def selected(self) -> bool:
        return bool(self.flags & AC_RADAR_CONTACT_SELECTED)


@dataclass(frozen=True)
class RadarFrame:
    flags: int
    player_object_id: int
    source_count: int
    range: float
    heading_degrees: float
    coordinate_east_west: float = 0.0
    coordinate_north_south: float = 0.0
    contacts: tuple[RadarContact, ...] = ()

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_RADAR_VALID)

    @property
    def truncated(self) -> bool:
        return bool(self.flags & AC_RADAR_TRUNCATED)

    @property
    def coordinates_valid(self) -> bool:
        return bool(self.flags & AC_RADAR_COORDINATES_VALID)

    @property
    def coordinates_enabled(self) -> bool:
        return bool(self.flags & AC_RADAR_COORDINATES_ENABLED)


@dataclass(frozen=True)
class Weather:
    flags: int = 0
    day_group_index: int = 0
    kind: int = AC_WEATHER_KIND_CLEAR
    weather_epoch: int = 0
    rain_intensity: float = 0.0
    cloud_coverage: float = 0.0
    wind_x: float = 0.0
    wind_y: float = 0.0
    fog_near: float = 0.0
    fog_far: float = 0.0
    fog_color: int = 0

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_WEATHER_VALID)

    @property
    def enabled(self) -> bool:
        return bool(self.flags & AC_WEATHER_ENABLED)

    @property
    def storm_capable(self) -> bool:
        return bool(self.flags & AC_WEATHER_STORM_CAPABLE)


@dataclass(frozen=True)
class ActionBarTab:
    first_spell: int
    copied_count: int
    source_count: int
    selected_spell_id: int


@dataclass(frozen=True)
class ActionBarSpell:
    spell_id: int
    icon_id: int
    icon_power_level: int
    flags: int
    school: int
    category: int
    bitfield: int
    target_type: int
    base_mana: int
    power: int
    display_order: int
    recovery_interval: float
    cooldown_duration: float
    cooldown_remaining: float
    name: str
    description: str

    @property
    def metadata_valid(self) -> bool:
        return bool(self.flags & AC_ACTION_SPELL_METADATA_VALID)

    @property
    def cooldown_active(self) -> bool:
        return bool(self.flags & AC_ACTION_SPELL_COOLDOWN_ACTIVE)


@dataclass(frozen=True)
class CombatBar:
    flags: int = 0
    attack_height: int = 0
    power_bar_mode: int = 0
    desired_power: float = 0.0
    charge_power: float = 0.0
    requested_power: float = 0.0
    queued_power: float = 0.0


@dataclass(frozen=True)
class BookPage:
    flags: int
    author_id: int
    text_length: int
    author: str
    text: str


@dataclass(frozen=True)
class BookFrame:
    """The v159 book session (#3987): retail's book window's book and the bridge's last request answer."""
    seq: int
    schema: int
    flags: int
    bridge_epoch: int
    book_iid: int
    book_generation: int
    max_pages: int
    max_chars_per_page: int
    source_page_count: int
    current_page: int
    scribe_id: int
    last_request_seq: int
    last_result: int
    last_refusal: int
    title: str
    scribe_name: str
    pages: tuple[BookPage, ...]

    @property
    def open(self) -> bool:
        return bool(self.flags & AC_BOOK_OPEN)

    @property
    def truncated(self) -> bool:
        return bool(self.flags & AC_BOOK_TRUNCATED)


@dataclass(frozen=True)
class ActionBarFrame:
    seq: int
    flags: int
    combat_mode: int
    presentation: int
    active_tab: int
    source_spell_count: int
    tabs: tuple[ActionBarTab, ...]
    spells: tuple[ActionBarSpell, ...]
    combat: CombatBar = CombatBar()

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_ACTION_BAR_VALID)

    @property
    def truncated(self) -> bool:
        return bool(self.flags & AC_ACTION_BAR_TRUNCATED)

    @property
    def spells_valid(self) -> bool:
        return bool(self.flags & AC_ACTION_BAR_SPELLS_VALID)

    @property
    def combat_valid(self) -> bool:
        return bool(self.flags & AC_ACTION_BAR_COMBAT_VALID)

    def spells_for_tab(self, tab_index: int) -> tuple[ActionBarSpell, ...]:
        if not 0 <= tab_index < len(self.tabs):
            return ()
        tab = self.tabs[tab_index]
        return self.spells[tab.first_spell:tab.first_spell + tab.copied_count]


@dataclass(frozen=True)
class OverlayFrame:
    seq: int
    width: int
    height: int
    pitch: int
    format: int
    flags: int
    pixels: bytes


@dataclass(frozen=True)
class LegacyViewState:
    control_seq: int
    control_flags: int
    requested_seq: int
    heartbeat_ms: int
    descriptor_seq: int
    frame_version: int
    flags: int
    published_request_seq: int
    bridge_epoch: int
    frame_sequence: int
    width: int
    height: int
    pitch: int
    format: int
    color_space: int
    slot_index: int
    capture_tick_ms: int
    failure: int
    prewarm_count: int
    dropped_frames: int

    @property
    def present(self) -> bool:
        return bool(self.flags & AC_LEGACY_FRAME_PRESENT)

    @property
    def producer_ready(self) -> bool:
        return bool(self.flags & AC_LEGACY_FRAME_PRODUCER_READY)

    def fresh_frame_reason(self, expected_request: int, baseline_sequence: int,
                           accepted_sequence: int) -> int:
        """Classify this bridge-published descriptor exactly as the UE consumer's
        AcceptFreshFrame would (issue #564)."""
        return classify_fresh_frame(
            self.flags, self.published_request_seq, self.frame_sequence,
            expected_request, baseline_sequence, accepted_sequence)


def fresh_frame_reason_name(reason: int) -> str:
    return _FRESH_REASON_NAMES.get(reason, "unknown")


def _frame_sequence_advanced(value: int, baseline: int) -> bool:
    # Mirror AcLegacy_FrameSequenceAdvanced: nonzero and strictly past the baseline
    # under signed 32-bit wraparound.
    if value == 0:
        return False
    delta = (value - baseline) & 0xFFFFFFFF
    if delta & 0x80000000:
        delta -= 0x100000000
    return delta > 0


def classify_fresh_frame(flags: int, request_seq: int, frame_sequence: int,
                         expected_request: int, baseline_sequence: int,
                         accepted_sequence: int) -> int:
    """Mirror of AcLegacy_ClassifyFreshFrame: the exact descriptor-driven clause that
    the UE consumer's AcceptFreshFrame enforces, in the same order."""
    if (flags & AC_LEGACY_FRAME_PRESENT) == 0:
        return AC_LEGACY_FRESH_NOT_PRESENT
    if request_seq != expected_request:
        return AC_LEGACY_FRESH_REQUEST_MISMATCH
    if not _frame_sequence_advanced(frame_sequence, baseline_sequence):
        return AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED
    if frame_sequence == accepted_sequence:
        return AC_LEGACY_FRESH_ALREADY_ACCEPTED
    return AC_LEGACY_FRESH_ACCEPT


@dataclass(frozen=True)
class LegacyInputState:
    event_write_seq: int
    event_read_seq: int
    result_write_seq: int
    result_read_seq: int
    status_flags: int
    failure: int
    cursor_did: int
    cursor_seq: int

    @property
    def ready(self) -> bool:
        return bool(self.status_flags & AC_LEGACY_INPUT_STATUS_READY)

    @property
    def text_mode(self) -> bool:
        return bool(self.status_flags & AC_LEGACY_INPUT_STATUS_TEXT_MODE)


@dataclass(frozen=True)
class CursorState:
    seq: int
    bridge_epoch: int
    commit_seq: int
    client_tick_ms: int
    input_fence: int
    source_did: int
    hotspot_x: int
    hotspot_y: int
    role: int
    mode: int
    flags: int
    classification: int
    application_generation: int
    busy_counter: int


@dataclass(frozen=True)
class LegacyInputResult:
    sequence: int
    bridge_epoch: int
    mode_generation: int
    status: int
    flags: int
    client_tick_ms: int
    cursor_did: int
    reserved: int


class SeedError(HarnessPreconditionError):
    """A legacy-input cursor seed could not be published or causally proven."""


def _legacy_slot_index(sequence: int) -> int:
    # Mirrors AcLegacyInput_SlotIndex: (sequence - 1) % capacity.
    return ((sequence - 1) & 0xFFFFFFFF) % LEGACY_INPUT_CAPACITY


def legacy_event_offset(sequence: int) -> int:
    return _LEGACY_EVENTS_OFF + _legacy_slot_index(sequence) * LEGACY_INPUT_EVENT_SIZE


def legacy_result_offset(sequence: int) -> int:
    return _LEGACY_RESULTS_OFF + _legacy_slot_index(sequence) * LEGACY_INPUT_RESULT_SIZE


def pack_mousemove_event(sequence, bridge_epoch, mode_generation, x, y, tick_ms):
    """Pack one synthetic WM_MOUSEMOVE AcLegacyInputEvent (128 bytes). Coordinates are in
    the AC CLIENT window's space (the bridge CallWindowProcW's them into the client)."""
    lparam = ((int(x) & 0xFFFF) | ((int(y) & 0xFFFF) << 16)) & 0xFFFFFFFF
    event = bytearray(LEGACY_INPUT_EVENT_SIZE)
    # 8 u32 header + 4 i32 (client/delta xy) + 4 u32 (tick, ime_flags, ime_count, reserved);
    # the trailing ime_text[32] u16 stays zero.
    struct.pack_into(
        "<8I4i4I", event, 0,
        sequence & 0xFFFFFFFF, bridge_epoch & 0xFFFFFFFF, mode_generation & 0xFFFFFFFF,
        AC_LEGACY_INPUT_TYPE_WINDOW, _WM_MOUSEMOVE, 0, lparam,
        AC_LEGACY_INPUT_EVENT_SYNTHETIC,
        int(x), int(y), 0, 0,
        tick_ms & 0xFFFFFFFF, 0, 0, 0,
    )
    return bytes(event)


def read_legacy_result(buf, sequence) -> LegacyInputResult:
    return LegacyInputResult(
        *struct.unpack_from("<8I", buf, legacy_result_offset(sequence))
    )


def _seq_ge(a: int, b: int) -> bool:
    """Wraparound-safe uint32 'a is at or after b' (RFC1982-style)."""
    return ((a - b) & 0xFFFFFFFF) < 0x80000000


def legacy_result_identity_valid(result: LegacyInputResult, epoch: int,
                                 expected_sequence: int) -> bool:
    """A result slot usable to DERIVE the current identity: it must be the slot the header
    says was last published (exact sequence), from the current epoch, populated, reserved
    clear, known flags only, status in the valid range. Requiring the sequence match stops a
    stale slot's contents from influencing the generation derivation."""
    return (
        result.sequence == expected_sequence and result.sequence != 0
        and result.bridge_epoch == epoch and result.mode_generation != 0
        and result.reserved == 0
        and (result.flags & ~_AC_LEGACY_INPUT_RESULT_FLAG_KNOWN) == 0
        and AC_LEGACY_INPUT_RESULT_CONSUMED <= result.status
        <= AC_LEGACY_INPUT_RESULT_FAILED
    )


def legacy_result_proves_seed(
    result: LegacyInputResult, sequence: int, epoch: int, generation: int
) -> bool:
    """A result that PROVES a seed event dispatched: exact (seq, epoch, gen), reserved
    clear, known flags only, a NON-FAILURE status (FAILED == rejected; a WM_MOUSEMOVE need
    not be CONSUMED), and CLIENT_REACHED (it reached the client's window proc)."""
    return (
        result.sequence == sequence and result.sequence != 0
        and result.bridge_epoch == epoch and result.mode_generation == generation
        and result.reserved == 0
        and (result.flags & ~_AC_LEGACY_INPUT_RESULT_FLAG_KNOWN) == 0
        and AC_LEGACY_INPUT_RESULT_CONSUMED <= result.status
        < AC_LEGACY_INPUT_RESULT_FAILED
        and (result.flags & AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED) != 0
    )


def plan_seed_batch(header: LegacyInputState, count: int) -> list:
    """Sequences a `count`-event seed batch will occupy, or raise SeedError.

    Requires an EMPTY event queue (no race with the UE mirror), result-ring headroom, and
    FAILS CLOSED before the uint32 sequence would cross zero (AcLegacyInput_NextSequence steps
    directly to 0 and a result with sequence 0 is rejected -- with no ABI change we cannot
    skip 0)."""
    if count < 1:
        raise SeedError("seed batch must have at least one event")
    if header.event_write_seq != header.event_read_seq:
        raise SeedError("legacy-input event queue is not empty; a writer is active")
    result_depth = (header.result_write_seq - header.result_read_seq) & 0xFFFFFFFF
    if result_depth > LEGACY_INPUT_CAPACITY:
        raise SeedError(f"legacy-input result depth {result_depth} is corrupt")
    if result_depth + count > LEGACY_INPUT_CAPACITY:
        raise SeedError("legacy-input result ring lacks headroom for the seed batch")
    start = header.event_write_seq & 0xFFFFFFFF
    seqs = [(start + i + 1) & 0xFFFFFFFF for i in range(count)]
    if any(s == 0 for s in seqs):
        raise SeedError(
            "seed batch would cross the uint32 sequence-zero boundary; failing closed"
        )
    return seqs


def derive_seed_identity(header, result_reader, epoch, v59_epoch=None):
    """Return (bridge_epoch, mode_generation) to stamp on seed events.

    `epoch` is the AUTHORITATIVE current bridge epoch -- the journal/cert epoch, which equals
    the bridge's g_bridgeEpoch that AcLegacyInput_ValidateEvent checks. (The v59 cursor_state
    epoch is 0 until the cursor producer first publishes -- the very thing the seed
    establishes -- so it CANNOT be the source.) When the v59 epoch is nonzero it is
    cross-checked as a consistency guard. Generation comes from the most recent VALID result
    slot (exact-sequence); with none, a documented nonzero bootstrap (1) the bridge accepts
    while g_modeGeneration is 0 and which the echoed result must later confirm."""
    if not epoch:
        raise SeedError("no authoritative bridge epoch available for the seed")
    if v59_epoch:  # only meaningful once the cursor producer has published
        if v59_epoch != epoch:
            raise SeedError(
                f"v59 cursor epoch {v59_epoch} disagrees with the bridge epoch {epoch}")
    if header.result_write_seq != 0:
        last = result_reader(header.result_write_seq)
        if legacy_result_identity_valid(last, epoch, header.result_write_seq):
            return (epoch, last.mode_generation)
    return (epoch, 1)


@dataclass(frozen=True)
class SeedProof:
    ok: bool
    reason: str
    bridge_epoch: int
    mode_generation: int
    final_sequence: int
    input_fence: int
    cursor_flags: int


@dataclass(frozen=True)
class Marker:
    marker_id: int
    flags: int
    anchor_kind: int
    anchor_guid: int
    anchor_coords: tuple[float, float, float]
    anchor_frac: float
    anchor_offset: tuple[float, float, float]
    orient_kind: int
    orient_guid: int
    orient_coords: tuple[float, float, float]
    orient_frac: float
    visual_kind: int
    shape: int
    color: int
    color2: int
    scale: float
    text: str


@dataclass(frozen=True)
class MarkersFrame:
    seq: int
    markers: tuple[Marker, ...]


@dataclass(frozen=True)
class InventoryItem:
    iid: int
    wield_loc: int
    item_type: int
    container_iid: int

    @property
    def wielded(self) -> bool:
        return self.wield_loc != 0

    @property
    def is_melee_weapon(self) -> bool:
        return bool(self.item_type & AC_TYPE_MELEE_WEAPON)

    @property
    def is_missile_weapon(self) -> bool:
        return bool(self.item_type & AC_TYPE_MISSILE_WEAPON)

    @property
    def is_caster(self) -> bool:
        return bool(self.item_type & AC_TYPE_CASTER)


@dataclass(frozen=True)
class InventoryFrame:
    seq: int
    player_iid: int
    flags: int
    items: tuple[InventoryItem, ...]

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_INV_VALID)

    def item_by_iid(self, iid: int) -> InventoryItem | None:
        for item in self.items:
            if item.iid == iid:
                return item
        return None


@dataclass(frozen=True)
class Vitals:
    seq: int
    flags: int
    player_iid: int
    health: tuple[int, int]   # (current, max)
    stamina: tuple[int, int]
    mana: tuple[int, int]

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_VITALS_VALID)

    @staticmethod
    def _fraction(pair: tuple[int, int]) -> float:
        cur, mx = pair
        return min(max(cur / mx, 0.0), 1.0) if mx > 0 else 0.0

    @property
    def health_fraction(self) -> float:
        return self._fraction(self.health)

    @property
    def stamina_fraction(self) -> float:
        return self._fraction(self.stamina)

    @property
    def mana_fraction(self) -> float:
        return self._fraction(self.mana)


@dataclass(frozen=True)
class ItemDetailRecord:
    """One AcItemDetailRecord (1024 bytes): the v60 detail half of an appraisal, carried
    on its own channel and joined to the UI-event appraisal on iid. See
    docs/item-detail-channel.md."""
    iid: int
    player_epoch: int
    detail_generation: int
    flags: int
    identity_state: int
    combat_state: int
    armor_state: int
    magic_state: int
    restriction_state: int
    text_state: int
    error_code: int
    text_length: int
    value_present_mask: int
    spell_count: int
    spell_capacity: int
    values: tuple[int, ...]   # 20 signed slots; only meaningful where the mask bit is set
    text: str                 # ASCII, decoded to text_length bytes
    spells: tuple[int, ...]   # spell_count client SpellID values (NOT DataIDs)
    # ADR 0046 P3-14c: the appraisal's enchantment bitfields (bits 0-15 enchanted, << 16
    # beneficial); enchant_state UNKNOWN (0) from a producer that did not read them.
    enchant_state: int = 0
    armor_enchant_bits: int = 0
    weapon_enchant_bits: int = 0
    resist_enchant_bits: int = 0
    # v107 (#1915): retail's remaining examine lines (AcItemDetailExtraPresent says which).
    extra_present_mask: int = 0
    item_flags: int = 0
    rare_id: int = 0
    imbued_effects: int = 0
    wield_requirements: tuple[tuple[int, int], ...] = ((0, 0), (0, 0), (0, 0))
    missile_defense: float = 0.0
    magic_defense: float = 0.0
    mana_conversion: float = 0.0
    elemental_damage: float = 0.0
    rating_present_mask: int = 0
    ratings: tuple[int, ...] = (0,) * 14
    item_level: int = 0
    item_max_level: int = 0
    caster_damage_type: int = 0
    examine: ItemExamine = ItemExamine()

    def value_present(self, slot: int) -> bool:
        """True iff values[slot] was OBSERVED. A clear bit means "unknown", NOT zero: an
        item tinkered zero times and an unread property are the same 32 bits, and
        conflating present-zero with absent is ADR 0017 invariant 6."""
        return bool((self.value_present_mask >> slot) & 1)

    @property
    def spells_truncated(self) -> bool:
        return bool(self.flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED)

    @property
    def text_truncated(self) -> bool:
        return bool(self.flags & AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED)


@dataclass(frozen=True)
class ItemDetailSnapshot:
    """The v60 AcItemDetailSnapshot header plus its populated records. seq == 0 is the
    initialized-but-never-published empty cache, not a fault: details are demand-driven."""
    seq: int
    schema: int
    byte_size: int
    player_epoch: int
    generation: int
    flags: int
    declared_count: int
    count: int
    records: tuple[ItemDetailRecord, ...]

    @property
    def overflowed(self) -> bool:
        return bool(self.flags & AC_ITEM_DETAIL_SNAPSHOT_OVERFLOW)


@dataclass(frozen=True)
class Teleport:
    """The v27 teleport/load-handshake state (AcTeleport), client(bridge) -> UE. While
    ACTIVE the bridge is withholding the client's 0x00A1 load-complete ack until UE reports
    the destination landblock streamed (or the fail-safe fires)."""
    seq: int
    flags: int
    teleport_seq: int    # monotonic; +1 each time a new hold begins (UE edge-detects this)
    dest_landblock: int  # landblock UE must stream before "ready" (0 until known)
    dest_cell_id: int    # full destination objcell_id (>= 0x100 cell => indoor/dungeon)
    held_ms: int         # how long the ack has been withheld so far (diagnostic)
    client_warp: float = 0.0  # acclient's OWN exit distortion 0..1 (0 = none, 1 = the central
                              # singularity); valid only while client_warp_valid. Taken from AcTeleport's
                              # _reserved, so this is layout-compatible, not a protocol bump.

    @property
    def active(self) -> bool:
        return bool(self.flags & AC_TP_ACTIVE)

    @property
    def client_exited(self) -> bool:
        """acclient has left portal space. The CUT edge -- and the MIDPOINT of its exit, not the start."""
        return bool(self.flags & AC_TP_CLIENT_EXITED)

    @property
    def client_warp_valid(self) -> bool:
        """acclient is driving its exit FOV arc, so client_warp is live."""
        return bool(self.flags & AC_TP_CLIENT_WARP)

    @property
    def client_mode_valid(self) -> bool:
        """SmartBox.creature_mode is valid for the current client session."""
        return bool(self.flags & AC_TP_CLIENT_MODE_VALID)

    @property
    def client_in_portal_space(self) -> bool:
        """The valid creature mode currently renders portal space rather than world space."""
        return bool(self.flags & AC_TP_CLIENT_PORTAL)


@dataclass(frozen=True)
class ScriptEvent:
    object_id: int
    script_id: int


@dataclass(frozen=True)
class ScriptEventsFrame:
    seq: int
    first_seq: int
    events: tuple[ScriptEvent, ...]


@dataclass(frozen=True)
class Selection:
    seq: int
    flags: int
    selected_iid: int
    health_fraction: float
    name: str

    @property
    def valid(self) -> bool:
        return bool(self.flags & AC_SEL_VALID)

    @property
    def has_target(self) -> bool:
        return bool(self.flags & AC_SEL_HAS_TARGET)

    @property
    def health_valid(self) -> bool:
        return bool(self.flags & AC_SEL_HEALTH_VALID)


@dataclass(frozen=True)
class UiCombat:
    other_iid: int
    damage_type: int
    amount: int            # signed hp removed this hit (magnitude)
    health_fraction: float # php: fraction of the OTHER party's max health removed [0,1]
    hit_part: int          # signed body-part index (defender path); -1 if absent
    name: str              # the other party's name (display only)
    text: str = ""         # verbatim retail prose when COMBAT_TEXT (victim/death; a resist with EVASION)


@dataclass(frozen=True)
class UiAppraisal:
    iid: int
    flags: int = 0
    item_type: int = 0
    value: int = 0
    encumbrance: int = 0
    workmanship: int = 0
    armor_level: int = 0
    damage_type: int = 0
    weapon_skill: int = 0
    weapon_damage: int = 0
    weapon_time: int = 0
    damage_variance: float = 0.0
    damage_mod: float = 0.0
    weapon_offense: float = 0.0
    weapon_defense: float = 0.0
    creature_health: int = 0
    creature_health_max: int = 0
    creature_stamina: int = 0
    creature_stamina_max: int = 0
    creature_mana: int = 0
    creature_mana_max: int = 0
    creature_strength: int = 0
    creature_endurance: int = 0
    creature_coordination: int = 0
    creature_quickness: int = 0
    creature_focus: int = 0
    creature_self: int = 0
    creature_level: int = 0
    armor_mods: tuple[float, ...] = (0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
    name: str = ""

    @property
    def success(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_SUCCESS)

    @property
    def has_name(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_NAME)

    @property
    def has_item_type(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_ITEM_TYPE)

    @property
    def has_value(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_VALUE)

    @property
    def has_encumbrance(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_ENCUMBRANCE)

    @property
    def has_workmanship(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_WORKMANSHIP)

    @property
    def has_armor_level(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_ARMOR_LEVEL)

    @property
    def has_armor(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_ARMOR)

    @property
    def has_weapon(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_WEAPON)

    @property
    def has_creature(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_CREATURE)

    @property
    def has_weapon_defense(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_WEAPON_DEFENSE)

    @property
    def has_creature_attributes(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES)

    @property
    def has_level(self) -> bool:
        return bool(self.flags & AC_APPRAISAL_HAS_LEVEL)


@dataclass(frozen=True)
class UiVitalChange:
    """v126 AcUiVitalChange: a heal, restore or periodic tick ACE sends only as text (#2341 S3)."""
    vital: int   # AcUiVital: 1 health, 2 stamina, 3 mana
    amount: int  # magnitude (>= 0); the direction is AC_UI_VITAL_CHANGE_RESTORE
    name: str = ""  # the other party (target when OUTGOING, else the healer/caster, or empty)


@dataclass(frozen=True)
class UiEvent:
    type: int
    flags: int
    combat: UiCombat | None = None
    appraisal: UiAppraisal | None = None
    chat: "UiChat | None" = None
    vital_change: UiVitalChange | None = None

    @property
    def outgoing(self) -> bool:
        return bool(self.flags & AC_UI_COMBAT_OUTGOING)

    @property
    def critical(self) -> bool:
        return bool(self.flags & AC_UI_COMBAT_CRITICAL)

    @property
    def evasion(self) -> bool:
        return bool(self.flags & AC_UI_COMBAT_EVASION)

    @property
    def combat_text(self) -> bool:
        return bool(self.flags & AC_UI_COMBAT_TEXT)


@dataclass(frozen=True)
class UiEventsFrame:
    seq: int
    first_seq: int
    events: tuple[UiEvent, ...]


@dataclass(frozen=True)
class UiChat:
    sender_iid: int
    target_iid: int
    chat_type: int
    secret_flags: int
    sender_name: str
    text: str


@dataclass(frozen=True)
class Snapshot:
    control: Control
    header: FrameHeader
    objects: tuple[AcObject, ...]
    overrides: tuple[TextureOverride, ...] = ()
    part_swaps: tuple[PartSwap, ...] = ()
    pal_shifts: tuple[PalShift, ...] = ()
    palettes: tuple[Palette, ...] = ()
    radar: RadarFrame = RadarFrame(0, 0, 0, 0.0, 0.0)
    weather: Weather = Weather()

    @property
    def player(self) -> AcObject | None:
        pid = self.header.player_object_id
        for obj in self.objects:
            if obj.object_id == pid:
                return obj
        return None

    def object_by_id(self, object_id: int) -> AcObject | None:
        for obj in self.objects:
            if obj.object_id == object_id:
                return obj
        return None


@dataclass(frozen=True)
class InputState:
    seq: int
    flags: int
    buttons: int
    turn_rate: float
    desired_heading: float
    use_object_iid: int
    use_seq: int
    use_verb: int
    attack_height: int
    attack_power: float
    animation_emote: int
    animation_emote_seq: int
    spell_id: int
    cast_seq: int
    selected_spell_id: int = 0
    select_spell_seq: int = 0
    favorite_cast_spell_id: int = 0
    favorite_cast_seq: int = 0
    ue_ready_landblock: int = 0
    ue_ready_seq: int = 0
    chat_command: str = ""
    chat_command_seq: int = 0
    desired_attack_power: float = 0.0
    desired_attack_power_seq: int = 0
    logoff_seq: int = 0
