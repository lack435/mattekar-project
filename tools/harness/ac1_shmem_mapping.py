"""ac1_shmem BridgeMapping: the live shared-memory reader/writer, and open_bridge."""
from __future__ import annotations

import os as _os
import sys as _sys
from dataclasses import replace
_HERE = _os.path.dirname(_os.path.abspath(__file__))
if _HERE not in _sys.path:
    _sys.path.insert(0, _HERE)

try:  # package import (tools.harness.*)
    from tools.harness.item_examine import parse_examine
    from tools.harness.ac1_shmem_character import _CharacterReaders
    from tools.harness.ac1_shmem_constants import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_model import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_model import (  # noqa: F401
        _seq_ge,
    )
    from tools.harness.ac1_shmem_checks import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_util import (  # noqa: F401
        _parse_marker, _parse_snapshot, _parse_ui_event,
    )
except ImportError:  # pragma: no cover - flat/script import
    from item_examine import parse_examine
    from ac1_shmem_character import _CharacterReaders
    from ac1_shmem_constants import *  # noqa: F401,F403
    from ac1_shmem_model import *  # noqa: F401,F403
    from ac1_shmem_model import (  # noqa: F401
        _seq_ge,
    )
    from ac1_shmem_checks import *  # noqa: F401,F403
    from ac1_shmem_util import (  # noqa: F401
        _parse_marker, _parse_snapshot, _parse_ui_event,
    )


# AcInput fields after the chat command (v110: chat_command is CHAT_COMMAND_MAX bytes, so these
# derive from it): chat_command_seq, _chat_reserved, then the aligned attack-power pair and logoff.
_CHAT_OFF = INPUT_OFF + INPUT_CHAT_COMMAND_OFF
_CHAT_SEQ_OFF = _CHAT_OFF + CHAT_COMMAND_MAX
_ATTACK_POWER_OFF = _CHAT_SEQ_OFF + 8
_LOGOFF_SEQ_OFF = _ATTACK_POWER_OFF + 8
assert _LOGOFF_SEQ_OFF + 8 == INPUT_OFF + INPUT_SIZE, "AcInput layout mirror drifted"


class BridgeMapping(_CharacterReaders):
    def __init__(self, mm: mmap.mmap, name: str, input_mutex: int | None = None):
        self.mm = mm
        self.name = name
        self.input_mutex = input_mutex

    def close(self) -> None:
        if self.input_mutex is not None:
            k32 = ctypes.WinDLL("kernel32", use_last_error=True)
            k32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
            k32.CloseHandle.argtypes = (wintypes.HANDLE,)
            k32.ReleaseMutex(self.input_mutex)
            k32.CloseHandle(self.input_mutex)
            self.input_mutex = None
        self.mm.close()

    def __enter__(self) -> "BridgeMapping":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def control(self) -> Control:
        magic, version, active, pid, maxobj, status = struct.unpack_from("<6I", self.mm, 0)
        return Control(magic, version, active, pid, maxobj, status, self.name)

    def require_contract(self) -> Control:
        ctl = self.control()
        if ctl.magic != MAGIC:
            raise HarnessPreconditionError(
                f"magic mismatch in {ctl.section_name}: 0x{ctl.magic:08X}"
            )
        if ctl.version != PROTOCOL_VERSION:
            raise HarnessPreconditionError(
                f"protocol mismatch: expected v{PROTOCOL_VERSION}, bridge has v{ctl.version}"
            )
        if ctl.max_objects != MAX_OBJECTS:
            raise HarnessPreconditionError(
                f"max_objects mismatch: expected {MAX_OBJECTS}, bridge has {ctl.max_objects}"
            )
        return ctl

    def snapshot(self, cap: int = MAX_OBJECTS, retries: int = 16) -> Snapshot:
        ctl = self.require_contract()
        for _ in range(retries):
            active = struct.unpack_from("<I", self.mm, 8)[0] & 1
            base = CONTROL_SIZE + active * FRAME_SIZE
            seq0 = struct.unpack_from("<I", self.mm, base)[0]
            if seq0 & 1:
                continue
            # Copy only the header plus the count-bounded regions instead of the
            # whole multi-megabyte frame: the copies sit inside the seqlock
            # window, so smaller copies also shrink the torn-read retry window.
            hdr = bytes(self.mm[base:base + FRAME_HDR])
            count = struct.unpack_from("<I", hdr, 4)[0]
            ovr_n, swap_n, shift_n, pal_n = struct.unpack_from("<4I", hdr, 64)
            n = min(count, cap, MAX_OBJECTS)
            objs = bytes(self.mm[base + FRAME_HDR:base + FRAME_HDR + n * OBJ_SIZE])
            ovr = bytes(self.mm[base + OVR_OFF:
                                base + OVR_OFF + min(ovr_n, MAX_OVERRIDES) * OVR_SIZE])
            swap = bytes(self.mm[base + SWAP_OFF:
                                 base + SWAP_OFF + min(swap_n, MAX_PART_SWAPS) * SWAP_SIZE])
            shift = bytes(self.mm[base + SHIFT_OFF:
                                  base + SHIFT_OFF + min(shift_n, MAX_PAL_SHIFTS) * SHIFT_SIZE])
            pal = bytes(self.mm[base + PAL_OFF:
                                base + PAL_OFF + min(pal_n, MAX_PALETTES) * PAL_SIZE])
            radar_hdr = bytes(self.mm[base + RADAR_OFF:base + RADAR_OFF + 32])
            radar_n = min(
                struct.unpack_from("<I", radar_hdr, 8)[0], MAX_RADAR_CONTACTS
            )
            radar_contacts = bytes(
                self.mm[base + RADAR_OFF + 32:
                        base + RADAR_OFF + 32 + radar_n * RADAR_CONTACT_SIZE]
            )
            weather = bytes(self.mm[base + WEATHER_OFF:base + WEATHER_OFF + WEATHER_SIZE])
            seq1 = struct.unpack_from("<I", self.mm, base)[0]
            if seq1 == seq0:
                return _parse_snapshot(
                    ctl, hdr, objs, ovr, swap, shift, pal,
                    radar_hdr, radar_contacts, weather, n, stale=False,
                )
        raise HarnessPreconditionError(
            f"could not acquire a consistent bridge snapshot after {retries} retries"
        )

    def read_overlay(self, last_seq: int | None = None, retries: int = 8) -> OverlayFrame | None:
        self.require_contract()
        for _ in range(retries):
            seq0 = struct.unpack_from("<I", self.mm, OVERLAY_OFF)[0]
            if seq0 & 1:
                continue
            if last_seq is not None and seq0 == last_seq:
                return None
            width, height, pitch, pixel_format, flags = struct.unpack_from(
                "<5I", self.mm, OVERLAY_OFF + 4
            )
            need = pitch * height
            errors = check_overlay_dims(width, height, pitch, need)
            if errors:
                raise HarnessPreconditionError("; ".join(errors))
            pixels = bytes(self.mm[OVERLAY_OFF + 32:OVERLAY_OFF + 32 + need])
            seq1 = struct.unpack_from("<I", self.mm, OVERLAY_OFF)[0]
            if seq1 == seq0:
                return OverlayFrame(seq0, width, height, pitch, pixel_format, flags, pixels)
        raise HarnessPreconditionError(
            f"could not acquire a consistent overlay after {retries} retries"
        )

    def read_legacy_view(self, retries: int = 8) -> LegacyViewState:
        self.require_contract()
        descriptor_off = LEGACY_VIEW_OFF + LEGACY_VIEW_CONTROL_SIZE
        for _ in range(retries):
            control_seq = struct.unpack_from("<I", self.mm, LEGACY_VIEW_OFF)[0]
            descriptor_seq = struct.unpack_from("<I", self.mm, descriptor_off)[0]
            if control_seq & 1 or descriptor_seq & 1:
                continue
            control = struct.unpack_from("<4I", self.mm, LEGACY_VIEW_OFF)
            descriptor = struct.unpack_from("<16I", self.mm, descriptor_off)
            if (struct.unpack_from("<I", self.mm, LEGACY_VIEW_OFF)[0] == control_seq and
                    struct.unpack_from("<I", self.mm, descriptor_off)[0] == descriptor_seq):
                return LegacyViewState(*control, *descriptor)
        raise HarnessPreconditionError(
            f"could not acquire a consistent legacy-view state after {retries} retries"
        )

    def read_legacy_input(self) -> LegacyInputState:
        self.require_contract()
        return LegacyInputState(*struct.unpack_from("<8I", self.mm, LEGACY_INPUT_OFF))

    def read_legacy_result_slot(self, sequence: int) -> LegacyInputResult:
        self.require_contract()
        return read_legacy_result(self.mm, sequence)

    # --- ADR 0024 C1c-1 legacy-input cursor seed (single, frida-free writer) -------
    def _input_k32(self):
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.CreateMutexW.restype = wintypes.HANDLE
        k32.CreateMutexW.argtypes = (wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR)
        k32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
        k32.WaitForSingleObject.restype = wintypes.DWORD
        k32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
        k32.CloseHandle.argtypes = (wintypes.HANDLE,)
        return k32

    def _atomic_store_u32(self, offset: int, value: int) -> None:
        # A 4-byte ALIGNED store is atomic on x86/x64 (Intel SDM), which is exactly what the
        # bridge's interlocked reader needs: it observes a complete old-or-new value, never a
        # torn one. (kernel32 does NOT export InterlockedExchange -- it is a compiler
        # intrinsic -- so it cannot be called through ctypes.) event_write_seq (+0) and
        # result_read_seq (+12) are 4-byte aligned relative to the aligned struct base.
        struct.pack_into("<I", self.mm, offset, value & 0xFFFFFFFF)

    def acquire_input_mutex(self, timeout_ms: int = 0) -> None:
        if self.input_mutex is not None:
            return
        k32 = self._input_k32()
        mutex_name = (INPUT_MUTEX_NAMES[0] if self.name.startswith("Global\\")
                      else INPUT_MUTEX_NAMES[1])
        handle = k32.CreateMutexW(None, False, mutex_name)
        if not handle:
            raise HarnessPreconditionError(
                f"could not open input mutex {mutex_name}: winerror {ctypes.get_last_error()}")
        wait = k32.WaitForSingleObject(handle, timeout_ms)
        if wait == WAIT_TIMEOUT:
            k32.CloseHandle(handle)
            raise SeedError("bridge input channel is already owned by another writer")
        if wait not in (WAIT_OBJECT_0, WAIT_ABANDONED):
            k32.CloseHandle(handle)
            raise HarnessPreconditionError(
                f"could not acquire input mutex: winerror {ctypes.get_last_error()}")
        self.input_mutex = handle

    def release_input_mutex(self) -> None:
        if self.input_mutex is None:
            return
        k32 = self._input_k32()
        k32.ReleaseMutex(self.input_mutex)
        k32.CloseHandle(self.input_mutex)
        self.input_mutex = None

    def _read_legacy_header_stable(self, retries: int = 8):
        # The bridge advances event/result seqs OUTSIDE the input mutex, so read the 8-u32
        # header until two consecutive reads agree (aligned 4-byte reads are atomic on x86;
        # the re-read guards a torn multi-field view). Returns None if it never settled --
        # the caller treats a non-stable header as "not proven yet" and never accepts it.
        prev = None
        for _ in range(retries):
            cur = LegacyInputState(*struct.unpack_from("<8I", self.mm, LEGACY_INPUT_OFF))
            if cur == prev:
                return cur
            prev = cur
        return None

    def _seed_proven(self, hdr, seqs, final_seq, epoch, generation):
        """True iff the STABLE header `hdr` shows our batch fully dispatched with the
        channel still healthy: READY, no failure, queue drained to EXACTLY our final
        sequence (no foreign event outside our range), and one result per event that proves
        it (full policy + CLIENT_REACHED + non-FAILED)."""
        if hdr is None or not hdr.ready or hdr.failure != AC_LEGACY_INPUT_FAILURE_NONE:
            return False
        if hdr.event_read_seq != final_seq or hdr.event_write_seq != final_seq:
            return False
        return all(legacy_result_proves_seed(
            self.read_legacy_result_slot(seq), seq, epoch, generation) for seq in seqs)

    def seed_cursor_valid(self, journal_epoch, points=None,
                          timeout: float = 3.0, poll: float = 0.02) -> SeedProof:
        """Establish the client cursor VALID flag (ADR 0024 C1c-1) by publishing a
        synthetic WM_MOUSEMOVE batch through the legacy-input ring and PROVING the resulting
        v59 commit is ours (input_fence == our final sequence + VALID). Pure shared memory;
        no frida. `journal_epoch` is the authoritative current bridge epoch. Requires the
        mapping opened writable WITHOUT the persistent input mutex
        (open_bridge(write=True, hold_input_mutex=False)); the mutex is held only around
        publication, released before the causal-proof poll. Fail-closed throughout."""
        self.require_contract()
        if not journal_epoch:
            raise SeedError("seed_cursor_valid requires the authoritative journal epoch")
        if points is None:
            points = [(400, 300), (416, 312), (408, 306)]
        header = self.read_legacy_input()
        if not header.ready:
            raise SeedError("legacy-input channel is not READY")
        if header.failure != AC_LEGACY_INPUT_FAILURE_NONE:
            raise SeedError(f"legacy-input channel reports failure {header.failure}")
        cursor0 = self.read_cursor_state()
        epoch, generation = derive_seed_identity(
            header, self.read_legacy_result_slot, journal_epoch,
            v59_epoch=cursor0.bridge_epoch)
        seqs = plan_seed_batch(header, len(points))
        final_seq = seqs[-1]
        tick = int(time.monotonic() * 1000) & 0xFFFFFFFF
        # Publish under the input mutex ONLY (released before the poll below).
        self.acquire_input_mutex(0)
        try:
            live = self.read_legacy_input()
            if (live.event_write_seq != header.event_write_seq or
                    live.event_read_seq != header.event_read_seq or not live.ready or
                    live.failure != AC_LEGACY_INPUT_FAILURE_NONE):
                raise SeedError("legacy-input channel changed/unhealthy before publication")
            for seq, (x, y) in zip(seqs, points):
                off = legacy_event_offset(seq)
                self.mm[off:off + LEGACY_INPUT_EVENT_SIZE] = pack_mousemove_event(
                    seq, epoch, generation, x, y, tick)
            self._atomic_store_u32(LEGACY_INPUT_OFF, final_seq)  # event_write_seq (field 0)
        finally:
            self.release_input_mutex()
        # Prove causally, mutex released: a STABLE header showing exact drain + healthy
        # channel + one proving result per event, AND our fence committed with VALID.
        deadline = time.monotonic() + timeout
        reason = "seed dispatch timed out"
        while time.monotonic() < deadline:
            hdr = self._read_legacy_header_stable()
            if not self._seed_proven(hdr, seqs, final_seq, epoch, generation):
                reason = ("legacy-input did not drain to exactly our batch with proving "
                          "results (or the channel went unhealthy)")
                time.sleep(poll)
                continue
            cur = self.read_cursor_state()
            if cur.input_fence != final_seq or not (cur.flags & AC_CURSOR_FLAG_VALID):
                reason = (f"cursor did not commit our fence (fence={cur.input_fence} "
                          f"want={final_seq} flags=0x{cur.flags:X})")
                time.sleep(poll)
                continue
            # Final recheck + ack UNDER the input mutex, so no writer can advance the
            # header/cursor/result state between the recheck and the acknowledgement. Only
            # advance result_read_seq FORWARD (never regress it, wraparound-safe).
            self.acquire_input_mutex(0)
            try:
                recheck = self._read_legacy_header_stable()
                cur2 = self.read_cursor_state()
                proven = (self._seed_proven(recheck, seqs, final_seq, epoch, generation)
                          and cur2.input_fence == final_seq
                          and bool(cur2.flags & AC_CURSOR_FLAG_VALID))
                if proven and _seq_ge(final_seq, recheck.result_read_seq):
                    # acknowledge (UE-side consume), advancing result_read_seq forward only
                    self._atomic_store_u32(LEGACY_INPUT_OFF + 12, final_seq)  # field 3
            finally:
                self.release_input_mutex()
            if proven:
                return SeedProof(True, "ok", epoch, generation, final_seq,
                                 cur2.input_fence, cur2.flags)
            reason = "seed proof did not hold on the final recheck under the mutex"
            time.sleep(poll)  # sleep AFTER releasing the mutex, never while holding it
        raise SeedError(reason)

    def read_cursor_state(self, retries: int = 8) -> CursorState:
        self.require_contract()
        for _ in range(retries):
            seq0 = struct.unpack_from("<I", self.mm, CURSOR_STATE_OFF)[0]
            if seq0 & 1:
                continue
            values = struct.unpack_from("<6I2i5Ii2I", self.mm, CURSOR_STATE_OFF)
            seq1 = struct.unpack_from("<I", self.mm, CURSOR_STATE_OFF)[0]
            if seq0 == seq1 and not (seq1 & 1) and values[14] == values[15] == 0:
                return CursorState(*values[:14])
        raise HarnessPreconditionError(
            f"could not acquire a consistent cursor state after {retries} retries"
        )

    def read_markers(self, last_seq: int | None = None, retries: int = 8) -> MarkersFrame | None:
        self.require_contract()
        for _ in range(retries):
            seq0, raw_count = struct.unpack_from("<2I", self.mm, MARKERS_OFF)
            if seq0 & 1:
                continue
            if last_seq is not None and seq0 == last_seq:
                return None
            if raw_count > MAX_MARKERS:
                raise HarnessPreconditionError(
                    f"marker count {raw_count} exceeds {MAX_MARKERS}"
                )
            blob = bytes(
                self.mm[MARKERS_OFF + 16:MARKERS_OFF + 16 + raw_count * MARKER_SIZE]
            )
            seq1 = struct.unpack_from("<I", self.mm, MARKERS_OFF)[0]
            if seq1 == seq0:
                markers = tuple(
                    _parse_marker(blob, index * MARKER_SIZE) for index in range(raw_count)
                )
                return MarkersFrame(seq0, markers)
        raise HarnessPreconditionError(
            f"could not acquire a consistent marker set after {retries} retries"
        )

    def bridge_epoch(self) -> int:
        """The authoritative current bridge epoch (g_bridgeEpoch), read WITHOUT the cert journal.
        The bridge derives g_bridgeEpoch from AcInventoryExtensionHeader.bridge_epoch, so this is
        the same value the cursor-seed identity needs -- readable from any live bridge (used by
        the disabled A/B arm, which has no cert-journal ring to read it from). bridge_epoch is the
        4th u32 of the extension header (magic, schema, byte_size, bridge_epoch)."""
        self.require_contract()
        return struct.unpack_from("<I", self.mm, INVENTORY_EXTENSION_OFF + 12)[0]

    def read_inventory(self, retries: int = 8) -> InventoryFrame:
        self.require_contract()
        for _ in range(retries):
            seq0, raw_count, player_iid, flags = struct.unpack_from(
                "<4I", self.mm, INVENTORY_OFF
            )
            if seq0 & 1:
                continue
            if raw_count > MAX_INVENTORY:
                raise HarnessPreconditionError(
                    f"inventory count {raw_count} exceeds {MAX_INVENTORY}"
                )
            blob = bytes(
                self.mm[INVENTORY_OFF + 16:INVENTORY_OFF + 16 + raw_count * INV_ITEM_SIZE]
            )
            seq1 = struct.unpack_from("<I", self.mm, INVENTORY_OFF)[0]
            if seq1 == seq0:
                items = tuple(
                    InventoryItem(*struct.unpack_from("<4I", blob, index * INV_ITEM_SIZE))
                    for index in range(raw_count)
                )
                return InventoryFrame(seq0, player_iid, flags, items)
        raise HarnessPreconditionError(
            f"could not acquire a consistent inventory after {retries} retries"
        )

    def read_vitals(self, retries: int = 8) -> Vitals:
        self.require_contract()
        for _ in range(retries):
            seq0, flags, player_iid, _reserved = struct.unpack_from("<4I", self.mm, VITALS_OFF)
            if seq0 & 1:
                continue
            hc, hm, sc, sm, mc, mm_ = struct.unpack_from("<6I", self.mm, VITALS_OFF + 16)
            seq1 = struct.unpack_from("<I", self.mm, VITALS_OFF)[0]
            if seq1 == seq0:
                return Vitals(seq0, flags, player_iid, (hc, hm), (sc, sm), (mc, mm_))
        raise HarnessPreconditionError(
            f"could not acquire a consistent vitals snapshot after {retries} retries"
        )

    @staticmethod
    def _parse_item_detail_record(blob: bytes, base: int) -> "ItemDetailRecord":
        (iid, player_epoch, detail_generation, flags, identity_state, combat_state,
         armor_state, magic_state, restriction_state, text_state, error_code,
         text_length, value_present_mask, spell_count, spell_capacity,
         _pad0) = struct.unpack_from("<16I", blob, base)
        if spell_count > ITEM_DETAIL_MAX_SPELLS:
            raise HarnessPreconditionError(
                f"item-detail spell_count {spell_count} exceeds {ITEM_DETAIL_MAX_SPELLS}"
            )
        # spell_capacity is echoed so a reader can detect a producer built against a
        # different bound; reject a mismatch exactly as the C++ reader does rather than
        # trusting a record whose layout we cannot vouch for.
        if spell_capacity != ITEM_DETAIL_MAX_SPELLS:
            raise HarnessPreconditionError(
                f"item-detail spell_capacity {spell_capacity} != {ITEM_DETAIL_MAX_SPELLS}"
            )
        if text_length >= ITEM_DETAIL_TEXT_MAX:
            raise HarnessPreconditionError(
                f"item-detail text_length {text_length} must be < {ITEM_DETAIL_TEXT_MAX}"
            )
        values = struct.unpack_from(
            f"<{ITEM_DETAIL_VALUE_COUNT}i", blob, base + ITEM_DETAIL_OFF_VALUES
        )
        text = blob[
            base + ITEM_DETAIL_OFF_TEXT: base + ITEM_DETAIL_OFF_TEXT + text_length
        ].decode("ascii")
        spells = (
            struct.unpack_from(f"<{spell_count}I", blob, base + ITEM_DETAIL_OFF_SPELLS)
            if spell_count else ()
        )
        enchant_state, armor_bits, weapon_bits, resist_bits = struct.unpack_from(
            "<4I", blob, base + ITEM_DETAIL_OFF_ENCHANT_STATE)
        extras = struct.unpack_from(ITEM_DETAIL_EXTRAS_FORMAT, blob, base + ITEM_DETAIL_OFF_EXTRAS)
        return ItemDetailRecord(
            iid, player_epoch, detail_generation, flags, identity_state, combat_state,
            armor_state, magic_state, restriction_state, text_state, error_code,
            text_length, value_present_mask, spell_count, spell_capacity,
            values, text, tuple(spells),
            enchant_state, armor_bits, weapon_bits, resist_bits,
            extra_present_mask=extras[0], item_flags=extras[1], rare_id=extras[2],
            imbued_effects=extras[3],
            wield_requirements=((extras[4], extras[5]), (extras[6], extras[7]),
                                (extras[8], extras[9])),
            missile_defense=extras[10], magic_defense=extras[11],
            mana_conversion=extras[12], elemental_damage=extras[13],
            rating_present_mask=extras[14], ratings=tuple(extras[15:29]),
            item_level=extras[29], item_max_level=extras[30], caster_damage_type=extras[31],
        )

    def read_item_details(self, retries: int = 8) -> ItemDetailSnapshot:
        """Read the v60 item-detail cache under its seqlock. An initialized-but-never-
        published section (seq == 0) is a valid EMPTY cache, not a fault -- details are
        demand-driven, so the section legitimately carries zero records until the first
        appraisal. Only a published snapshot (seq != 0) must satisfy the schema gate."""
        self.require_contract()
        off = ITEM_DETAIL_SNAPSHOT_OFF
        for _ in range(retries):
            (seq0, schema, byte_size, player_epoch, generation, flags,
             declared, count, _frame_lo, _frame_hi) = struct.unpack_from(
                "<10I", self.mm, off
            )
            if seq0 & 1:
                continue
            if byte_size != ITEM_DETAIL_SNAPSHOT_SIZE:
                raise HarnessPreconditionError(
                    f"item-detail byte_size {byte_size} != {ITEM_DETAIL_SNAPSHOT_SIZE}"
                )
            # Schema is validated UNCONDITIONALLY, matching FAcBridgeReader::ReadItemDetails
            # -- the section is initialized to schema 2 even before the first publish, so an
            # empty (seq 0) snapshot must still carry it. A fixture that passed here while
            # UE rejected it would be worse than useless.
            if schema != AC_ITEM_DETAIL_SCHEMA:
                raise HarnessPreconditionError(
                    f"item-detail schema {schema} != {AC_ITEM_DETAIL_SCHEMA}"
                )
            if count > ITEM_DETAIL_MAX:
                raise HarnessPreconditionError(
                    f"item-detail count {count} exceeds {ITEM_DETAIL_MAX}"
                )
            blob = bytes(
                self.mm[off + 64: off + 64 + count * ITEM_DETAIL_RECORD_SIZE]
            )
            examine = bytes(self.mm[ITEM_EXAMINE_OFF:ITEM_EXAMINE_OFF + count * ITEM_EXAMINE_RECORD_SIZE])
            seq1 = struct.unpack_from("<I", self.mm, off)[0]
            if seq1 == seq0:
                records = tuple(
                    self._parse_item_detail_record(blob, i * ITEM_DETAIL_RECORD_SIZE)
                    for i in range(count)
                )
                records = tuple(replace(record, examine=parse_examine(
                    examine[i * ITEM_EXAMINE_RECORD_SIZE:(i + 1) * ITEM_EXAMINE_RECORD_SIZE],
                    (record.iid, record.player_epoch, record.detail_generation)))
                    for i, record in enumerate(records))
                return ItemDetailSnapshot(seq0, schema, byte_size, player_epoch,
                                          generation, flags, declared, count, records)
        raise HarnessPreconditionError(
            f"could not acquire a consistent item-detail snapshot after {retries} retries"
        )

    def read_teleport(self, retries: int = 8) -> Teleport:
        self.require_contract()
        for _ in range(retries):
            # 6I then a float: client_warp occupies the first of AcTeleport's two _reserved words, so the
            # struct is still 32 bytes and this stays a layout-compatible read (see ac_bridge_protocol.h).
            (seq0, flags, teleport_seq, dest_landblock, dest_cell_id, held_ms,
             client_warp) = struct.unpack_from("<6If", self.mm, TELEPORT_OFF)
            if seq0 & 1:
                continue
            seq1 = struct.unpack_from("<I", self.mm, TELEPORT_OFF)[0]
            if seq1 == seq0:
                return Teleport(seq0, flags, teleport_seq, dest_landblock, dest_cell_id, held_ms,
                                client_warp)
        raise HarnessPreconditionError(
            f"could not acquire a consistent teleport snapshot after {retries} retries"
        )

    def read_script_events(self, retries: int = 8) -> ScriptEventsFrame:
        self.require_contract()
        for _ in range(retries):
            seq0 = struct.unpack_from("<I", self.mm, SCRIPT_EVENTS_OFF)[0]
            count = min(seq0, MAX_SCRIPT_EVENTS)
            first = (seq0 - count) & 0xFFFFFFFF
            events = []
            for offset in range(count):
                cursor = (first + offset) & 0xFFFFFFFF
                slot = cursor % MAX_SCRIPT_EVENTS
                off = SCRIPT_EVENTS_OFF + 16 + slot * SCRIPT_EVENT_SIZE
                object_id, script_id = struct.unpack_from("<2I", self.mm, off)
                events.append(ScriptEvent(object_id, script_id))
            seq1 = struct.unpack_from("<I", self.mm, SCRIPT_EVENTS_OFF)[0]
            if seq1 == seq0:
                return ScriptEventsFrame(seq0, first, tuple(events))
        raise HarnessPreconditionError(
            f"could not acquire a consistent script-event ring after {retries} retries"
        )

    def read_selection(self, retries: int = 8) -> Selection:
        self.require_contract()
        for _ in range(retries):
            seq0, flags, iid = struct.unpack_from("<3I", self.mm, SELECTION_OFF)
            if seq0 & 1:
                continue
            (health,) = struct.unpack_from("<f", self.mm, SELECTION_OFF + 12)
            name_bytes = bytes(
                self.mm[SELECTION_OFF + 16:SELECTION_OFF + 16 + SELECTION_NAME_MAX]
            )
            seq1 = struct.unpack_from("<I", self.mm, SELECTION_OFF)[0]
            if seq1 == seq0:
                name = name_bytes.split(b"\0", 1)[0].decode("utf-8", errors="replace")
                return Selection(seq0, flags, iid, health, name)
        raise HarnessPreconditionError(
            f"could not acquire a consistent selection snapshot after {retries} retries"
        )

    def read_ui_events(self, retries: int = 8) -> UiEventsFrame:
        self.require_contract()
        for _ in range(retries):
            seq0 = struct.unpack_from("<I", self.mm, UI_EVENTS_OFF)[0]
            count = min(seq0, MAX_UI_EVENTS)
            first = (seq0 - count) & 0xFFFFFFFF
            events = []
            for offset in range(count):
                cursor = (first + offset) & 0xFFFFFFFF
                slot = cursor % MAX_UI_EVENTS
                events.append(_parse_ui_event(self.mm, UI_EVENTS_OFF + 16 + slot * UI_EVENT_SIZE))
            seq1 = struct.unpack_from("<I", self.mm, UI_EVENTS_OFF)[0]
            if seq1 == seq0:
                return UiEventsFrame(seq0, first, tuple(events))
        raise HarnessPreconditionError(
            f"could not acquire a consistent ui-event ring after {retries} retries"
        )

    def read_action_bar(self, retries: int = 8) -> ActionBarFrame:
        self.require_contract()
        for _ in range(retries):
            header = struct.unpack_from("<8I", self.mm, ACTION_BAR_OFF)
            (seq0, flags, combat_mode, presentation, active_tab, raw_tab_count,
             raw_spell_count, source_spell_count) = header
            if seq0 & 1:
                continue
            if raw_tab_count > ACTION_BAR_TAB_COUNT:
                raise HarnessPreconditionError(
                    f"action bar tab count {raw_tab_count} exceeds {ACTION_BAR_TAB_COUNT}"
                )
            if raw_spell_count > ACTION_BAR_MAX_SPELLS:
                raise HarnessPreconditionError(
                    f"action bar spell count {raw_spell_count} exceeds {ACTION_BAR_MAX_SPELLS}"
                )
            combat_values = struct.unpack_from("<4I4f", self.mm, ACTION_BAR_OFF + 32)
            combat = CombatBar(
                combat_values[0], combat_values[1], combat_values[2],
                combat_values[4], combat_values[5], combat_values[6], combat_values[7],
            )
            tabs_blob = bytes(
                self.mm[ACTION_BAR_OFF + 64:
                        ACTION_BAR_OFF + 64 + raw_tab_count * ACTION_BAR_TAB_SIZE]
            )
            spells_base = ACTION_BAR_OFF + 64 + ACTION_BAR_TAB_COUNT * ACTION_BAR_TAB_SIZE
            spells_blob = bytes(
                self.mm[spells_base:spells_base + raw_spell_count * ACTION_BAR_SPELL_SIZE]
            )
            seq1 = struct.unpack_from("<I", self.mm, ACTION_BAR_OFF)[0]
            if seq1 != seq0:
                continue
            tabs = tuple(
                ActionBarTab(*struct.unpack_from("<4I", tabs_blob, i * ACTION_BAR_TAB_SIZE))
                for i in range(raw_tab_count)
            )
            spells = []
            for i in range(raw_spell_count):
                off = i * ACTION_BAR_SPELL_SIZE
                values = struct.unpack_from("<8I3i3f", spells_blob, off)
                name = spells_blob[off + 56:off + 56 + ACTION_BAR_SPELL_NAME_MAX]
                description = spells_blob[
                    off + 120:off + 120 + ACTION_BAR_SPELL_DESC_MAX
                ]
                spells.append(ActionBarSpell(
                    *values,
                    name.split(b"\0", 1)[0].decode("utf-8", errors="replace"),
                    description.split(b"\0", 1)[0].decode("utf-8", errors="replace"),
                ))
            return ActionBarFrame(
                seq0, flags, combat_mode, presentation, active_tab,
                source_spell_count, tabs, tuple(spells), combat,
            )
        raise HarnessPreconditionError(
            f"could not acquire a consistent action-bar snapshot after {retries} retries"
        )

    def read_book(self, retries: int = 8) -> BookFrame:
        """The v159 book session (#3987) under its seqlock: the header, then its page_count pages."""
        self.require_contract()
        for _ in range(retries):
            seq0 = struct.unpack_from("<I", self.mm, BOOK_OFF)[0]
            if seq0 & 1:
                continue
            header = bytes(self.mm[BOOK_OFF:BOOK_OFF + BOOK_SESSION_HEADER_SIZE])
            values = struct.unpack_from("<10Ii5I", header, 0)
            page_count = values[9]
            if page_count > AC_BOOK_MAX_PAGES:
                raise HarnessPreconditionError(f"book page count {page_count} exceeds {AC_BOOK_MAX_PAGES}")
            pages_off = BOOK_OFF + BOOK_SESSION_HEADER_SIZE
            blob = bytes(self.mm[pages_off:pages_off + page_count * BOOK_PAGE_SIZE])
            if struct.unpack_from("<I", self.mm, BOOK_OFF)[0] != seq0:
                continue

            def text(raw: bytes) -> str:
                return raw.split(b"\0", 1)[0].decode("cp1252", errors="replace")  # the client's Windows-1252 text

            pages = []
            for index in range(page_count):
                off = index * BOOK_PAGE_SIZE
                flags, author_id, text_length, _reserved = struct.unpack_from("<4I", blob, off)
                author = text(blob[off + 16:off + 16 + AC_BOOK_AUTHOR_MAX])
                body = text(blob[off + 16 + AC_BOOK_AUTHOR_MAX:off + BOOK_PAGE_SIZE])
                pages.append(BookPage(flags, author_id, text_length, author, body))
            (seq, schema, flags, epoch, iid, generation, max_pages, max_chars, source_count, _count,
             current_page, scribe_id, last_seq, last_result, last_refusal, _reserved) = values
            return BookFrame(
                seq0, schema, flags, epoch, iid, generation, max_pages, max_chars, source_count, current_page,
                scribe_id, last_seq, last_result, last_refusal, text(header[64:64 + AC_BOOK_TITLE_MAX]),
                text(header[64 + AC_BOOK_TITLE_MAX:64 + AC_BOOK_TITLE_MAX + AC_BOOK_AUTHOR_MAX]), tuple(pages))
        raise HarnessPreconditionError(f"could not acquire a consistent book snapshot after {retries} retries")

    def input_state(self) -> InputState:
        vals = struct.unpack_from("<3I2f3IIf10I", self.mm, INPUT_OFF)
        command = bytes(self.mm[_CHAT_OFF:_CHAT_OFF + CHAT_COMMAND_MAX]).split(b"\0", 1)[0]
        command_seq = struct.unpack_from("<I", self.mm, _CHAT_SEQ_OFF)[0]
        attack_power, attack_power_seq = struct.unpack_from("<fI", self.mm, _ATTACK_POWER_OFF)
        logoff_seq = struct.unpack_from("<I", self.mm, _LOGOFF_SEQ_OFF)[0]
        return InputState(*vals, command.decode("utf-8", errors="replace"), command_seq,
                          attack_power, attack_power_seq, logoff_seq)

    def write_input(
        self,
        *,
        seq: int,
        flags: int = AC_INPUT_ENABLED,
        buttons: int = 0,
        turn_rate: float = 0.0,
        desired_heading: float = 0.0,
        use_object_iid: int | None = None,
        use_seq: int | None = None,
        use_verb: int | None = None,
        attack_height: int = AC_ATK_HEIGHT_UNDEF,
        attack_power: float = 0.0,
        animation_emote: int | None = None,
        animation_emote_seq: int | None = None,
        spell_id: int | None = None,
        cast_seq: int | None = None,
        selected_spell_id: int | None = None,
        select_spell_seq: int | None = None,
    ) -> None:
        cur = self.input_state()
        iid = cur.use_object_iid if use_object_iid is None else use_object_iid
        use_counter = cur.use_seq if use_seq is None else use_seq
        verb = cur.use_verb if use_verb is None else use_verb
        emote = cur.animation_emote if animation_emote is None else animation_emote
        emote_counter = (cur.animation_emote_seq if animation_emote_seq is None
                         else animation_emote_seq)
        spell = cur.spell_id if spell_id is None else spell_id
        cast_counter = cur.cast_seq if cast_seq is None else cast_seq
        selected_spell = (cur.selected_spell_id if selected_spell_id is None
                          else selected_spell_id)
        select_counter = (cur.select_spell_seq if select_spell_seq is None
                          else select_spell_seq)
        struct.pack_into(
            "<3I2f3IIf6I",
            self.mm,
            INPUT_OFF,
            seq,
            flags,
            buttons,
            turn_rate,
            desired_heading,
            iid,
            use_counter,
            verb,
            attack_height,
            attack_power,
            emote,
            emote_counter,
            spell,
            cast_counter,
            selected_spell,
            select_counter,
        )

    def request_animation_emote(self, motion_id: int) -> int | None:
        if motion_id not in VALID_ANIMATION_EMOTES:
            return None
        seq = (self.input_state().animation_emote_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<I", self.mm, INPUT_OFF + 40, motion_id)
        struct.pack_into("<I", self.mm, INPUT_OFF + 44, seq)
        return seq

    def request_spell_cast(self, spell_id: int) -> int | None:
        # One-shot cast channel (v26): store the spell id, then bump cast_seq. The bridge
        # edge-detects the counter and calls the client's own CastSpell once. Rejects the
        # trivially-invalid zero id (a cleared channel must never cast); the client
        # validates whether a nonzero id names a real spell. spell_id @+48, cast_seq @+52.
        if spell_id == 0:
            return None
        seq = (self.input_state().cast_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<Q", self.mm, INPUT_OFF + 48,
                         (seq << 32) | (spell_id & 0xFFFFFFFF))
        return seq

    def request_spell_selection(self, spell_id: int) -> int | None:
        if spell_id == 0:
            return None
        seq = (self.input_state().select_spell_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<Q", self.mm, INPUT_OFF + 56,
                         (seq << 32) | (spell_id & 0xFFFFFFFF))
        return seq

    def request_favorite_spell_cast(self, spell_id: int) -> int | None:
        if spell_id == 0:
            return None
        seq = (self.input_state().favorite_cast_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<Q", self.mm, INPUT_OFF + 64,
                         (seq << 32) | (spell_id & 0xFFFFFFFF))
        return seq

    def request_chat_command(self, command: str) -> int | None:
        payload = command.encode("utf-8")
        if not payload or len(payload) >= CHAT_COMMAND_MAX or b"\0" in payload:
            return None
        seq = (self.input_state().chat_command_seq + 1) & 0xFFFFFFFF
        self.mm[_CHAT_OFF:_CHAT_OFF + CHAT_COMMAND_MAX] = (
            payload + b"\0" * (CHAT_COMMAND_MAX - len(payload)))
        struct.pack_into("<I", self.mm, _CHAT_SEQ_OFF, seq)
        return seq

    def request_attack_power(self, power: float) -> int | None:
        if not math.isfinite(power) or not 0.0 <= power <= 1.0:
            return None
        seq = (self.input_state().desired_attack_power_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<fI", self.mm, _ATTACK_POWER_OFF, power, seq)
        return seq

    def request_logoff(self) -> int:
        # One-shot session logoff (v54): payload-free, so bumping the counter IS the
        # request. The bridge edge-detects it and calls the client's own deferred
        # LogOffCharacter once, returning the character to select.
        seq = (self.input_state().logoff_seq + 1) & 0xFFFFFFFF
        struct.pack_into("<I", self.mm, _LOGOFF_SEQ_OFF, seq)
        return seq

    def heartbeat(self, *, seq: int, flags: int = AC_INPUT_ENABLED, count: int = 1,
                  period: float = 1 / 120) -> int:
        for _ in range(count):
            self.write_input(seq=seq, flags=flags, buttons=0)
            seq += 1
            time.sleep(period)
        return seq

    def _request_object_command(self, verb: int, object_id: int) -> int:
        use_seq = (self.input_state().use_seq + 1) & 0xFFFFFFFF
        # Publish use_seq last by preserving button heartbeat separately from this
        # one-shot channel. The bridge edge-detects use_seq.
        struct.pack_into("<I", self.mm, INPUT_OFF + 20, object_id)
        struct.pack_into("<I", self.mm, INPUT_OFF + 28, verb)
        struct.pack_into("<I", self.mm, INPUT_OFF + 24, use_seq)
        return use_seq

    def request_select(self, object_id: int) -> int:
        return self._request_object_command(AC_USE_VERB_SELECT, object_id)

    def request_use(self, object_id: int) -> int:
        # USE on an inventory weapon wields it; USE on a wielded one stows it
        # (retail double-click parity through ItemHolder::UseObject).
        return self._request_object_command(AC_USE_VERB_USE, object_id)

    def release_input(self, *, flags: int = AC_INPUT_ENABLED, heartbeats: int = 30,
                      period: float = 1 / 120) -> None:
        seq = self.input_state().seq + 1
        for _ in range(heartbeats):
            self.write_input(seq=seq, flags=flags, buttons=0,
                             attack_height=AC_ATK_HEIGHT_UNDEF, attack_power=0.0)
            seq += 1
            time.sleep(period)


def open_bridge(write: bool = False, hold_input_mutex: bool = True) -> BridgeMapping:
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    k32.CloseHandle.argtypes = (wintypes.HANDLE,)
    k32.CreateMutexW.restype = wintypes.HANDLE
    k32.CreateMutexW.argtypes = (wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR)
    k32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    k32.WaitForSingleObject.restype = wintypes.DWORD

    desired = FILE_MAP_READ | (FILE_MAP_WRITE if write else 0)
    handle = None
    name = None
    for candidate in NAMES:
        handle = k32.OpenFileMappingW(desired, False, candidate)
        if handle:
            name = candidate
            break
    if not handle or name is None:
        mode = "read/write" if write else "read"
        raise HarnessPreconditionError(
            f"bridge shared memory not found for {mode}: {', '.join(NAMES)}"
        )

    mm = None
    try:
        access = mmap.ACCESS_WRITE if write else mmap.ACCESS_READ
        mm = mmap.mmap(-1, TOTAL, tagname=name, access=access)
    except OSError as exc:
        raise HarnessPreconditionError(f"could not map {name}: {exc}") from exc
    finally:
        k32.CloseHandle(handle)

    input_mutex = None
    if write and hold_input_mutex:
        mutex_name = INPUT_MUTEX_NAMES[0] if name.startswith("Global\\") else INPUT_MUTEX_NAMES[1]
        input_mutex = k32.CreateMutexW(None, False, mutex_name)
        if not input_mutex:
            mm.close()
            raise HarnessPreconditionError(
                f"could not open input-writer mutex {mutex_name}: winerror {ctypes.get_last_error()}"
            )
        wait_result = k32.WaitForSingleObject(input_mutex, 0)
        if wait_result == WAIT_TIMEOUT:
            k32.CloseHandle(input_mutex)
            mm.close()
            raise HarnessPreconditionError(
                "bridge input channel is already owned by another writer"
            )
        if wait_result not in (WAIT_OBJECT_0, WAIT_ABANDONED):
            k32.CloseHandle(input_mutex)
            mm.close()
            raise HarnessPreconditionError(
                f"could not acquire input-writer mutex: winerror {ctypes.get_last_error()}"
            )
    return BridgeMapping(mm, name, input_mutex=input_mutex)


def wait_for_frame_advance(mapping: BridgeMapping, start_index: int, timeout: float) -> Snapshot:
    deadline = time.monotonic() + timeout
    last = mapping.snapshot()
    while time.monotonic() < deadline:
        snap = mapping.snapshot()
        if snap.header.frame_index != start_index:
            return snap
        last = snap
        time.sleep(0.05)
    raise HarnessPreconditionError(
        f"writer frame_index did not advance from {start_index} within {timeout:.1f}s "
        f"(last={last.header.frame_index})"
    )


def frame_delta(mapping: BridgeMapping, duration: float) -> tuple[Snapshot, Snapshot]:
    first = mapping.snapshot()
    time.sleep(max(duration, 0.0))
    second = mapping.snapshot()
    return first, second
