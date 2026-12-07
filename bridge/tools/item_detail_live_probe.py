"""Bounded live inspector for ADR 0017 P9b1's v60 item-detail channel.

  py bridge/tools/item_detail_live_probe.py [iid ...]   # after appraise(<iid>)

Passive read-only mapping: never creates the section, never acknowledges anything.
Prints the snapshot header and each record's per-group states, present values, and
spell list.

It deliberately reports two distinctions that are easy to get wrong and impossible
to see from the raw bytes:

  * a slot ABSENT (mask bit clear) versus present-and-zero. An item tinkered zero
    times and an unread property are the same 32 bits; only the mask separates them,
    and conflating them violates ADR 0017 invariant 6.
  * spell_count 0 with magic_state KNOWN ("this item has no spells") versus
    magic_state UNKNOWN ("we have not read them"). The client stores the former as a
    NULL _spellBook pointer, which looks identical to a failed read in a debugger.

It also flags any slot that is non-zero while its mask bit is clear, which would
mean the producer wrote a value without declaring it.

No compile-time or offline check can detect a slot wired to the WRONG ordinal --
that is what this probe plus re/offsets/item-detail-appraisal.md are for. Re-run it
whenever the capture path changes.
"""
import ctypes
import mmap
import os
import struct
import sys
from ctypes import wintypes

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shmem_read as s

SLOTS = [
    "wield_requirements", "wield_skill_type", "wield_difficulty",
    "current_mana", "maximum_mana", "spellcraft", "arcane_lore",
    "skill_level_limit", "material_type", "gem_count", "gem_type",
    "item_level(RESERVED)", "heritage(RESERVED)", "allegiance_rank(RESERVED)",
    "tinker_count", "imbued_effect(RESERVED)",
    "activation_skill", "r17", "r18", "r19",
]
STATE = {0: "UNKNOWN", 1: "PENDING", 2: "KNOWN", 3: "STALE", 4: "FAILED"}

OpenFileMapping = ctypes.windll.kernel32.OpenFileMappingW
OpenFileMapping.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
OpenFileMapping.restype = wintypes.HANDLE

handle = None
for name in s.NAMES:
    handle = OpenFileMapping(0x0004, False, name)
    if handle:
        print(f"section: {name}")
        break
if not handle:
    print("no section found")
    raise SystemExit(1)

mm = mmap.mmap(-1, s.TOTAL, tagname=name, access=mmap.ACCESS_READ)
off = s.ITEM_DETAIL_SNAPSHOT_OFF


def read_stable_snapshot(retries=8):
    """Seqlock double-read: copy the header + used records only while seq is even and
    unchanged across the copy, so the probe never reports a snapshot torn mid-publish."""
    for _ in range(retries):
        seq0 = struct.unpack_from("<I", mm, off)[0]
        if seq0 & 1:
            continue
        n = min(struct.unpack_from("<I", mm, off + 28)[0], s.ITEM_DETAIL_MAX)
        blob = bytes(mm[off:off + 64 + n * s.ITEM_DETAIL_RECORD_SIZE])
        if struct.unpack_from("<I", mm, off)[0] == seq0:
            return blob, n
    print("could not acquire a stable snapshot (writer busy)")
    raise SystemExit(1)


snap, count = read_stable_snapshot()
(seq, schema, byte_size, player_epoch, generation, flags, declared,
 count) = struct.unpack_from("<10I", snap)[:8]
print(f"snapshot: seq={seq} schema={schema} byte_size={byte_size} "
      f"player_epoch={player_epoch} generation={generation} flags={flags} "
      f"declared={declared} count={count}")
print(f"  stable(seq even)={(seq % 2) == 0}  overflow_flag={(flags & 1) != 0}")
if byte_size != s.ITEM_DETAIL_SNAPSHOT_SIZE:
    print(f"  !! byte_size mismatch, expected {s.ITEM_DETAIL_SNAPSHOT_SIZE}")

wanted = {int(a, 0) for a in sys.argv[1:]}
shown = 0
for i in range(count):
    r = 64 + i * s.ITEM_DETAIL_RECORD_SIZE
    (iid, pepoch, dgen, rflags, ident, combat, armor, magic, restrict, text_state,
     err, text_len, mask, spell_count, spell_cap, _pad) = struct.unpack_from("<16I", snap, r)
    if (wanted and iid not in wanted) or (not wanted and shown >= 8):
        continue
    shown += 1
    print(f"\n  record[{i}] iid=0x{iid:08X} player_epoch={pepoch} detail_generation={dgen} flags={rflags}")
    print(f"    states: identity={STATE.get(ident)} combat={STATE.get(combat)} "
          f"armor={STATE.get(armor)} magic={STATE.get(magic)} "
          f"restriction={STATE.get(restrict)} text={STATE.get(text_state)}")
    print(f"    value_present_mask=0x{mask:05X} spell_count={spell_count} spell_capacity={spell_cap}")
    enchant_state, armor_bits, weapon_bits, resist_bits = struct.unpack_from(
        "<4I", snap, r + s.ITEM_DETAIL_OFF_ENCHANT_STATE)
    print(f"    enchant_state={STATE.get(enchant_state)} armor_bits=0x{armor_bits:08X} "
          f"weapon_bits=0x{weapon_bits:08X} resist_bits=0x{resist_bits:08X}")
    values = struct.unpack_from("<20i", snap, r + s.ITEM_DETAIL_OFF_VALUES)
    for slot in range(20):
        present = (mask >> slot) & 1
        if present:
            print(f"      [{slot:2d}] {SLOTS[slot]:<28} = {values[slot]}")
        elif values[slot] != 0:
            print(f"      [{slot:2d}] {SLOTS[slot]:<28} !! absent but non-zero: {values[slot]}")
    absent = [SLOTS[x] for x in range(17) if not ((mask >> x) & 1)]
    if absent:
        print(f"      absent (render as UNKNOWN, never 0): {', '.join(absent)}")
    if spell_count:
        spells = struct.unpack_from(f"<{spell_count}I", snap, r + s.ITEM_DETAIL_OFF_SPELLS)
        print(f"      spells: {', '.join('0x%X' % x for x in spells)}")
    else:
        print(f"      spells: none (magic_state={STATE.get(magic)} -- "
              f"{'KNOWN empty, item genuinely has no spells' if magic == 2 else 'UNREAD'})")
    if text_len:
        clip = min(text_len, s.ITEM_DETAIL_TEXT_MAX - 1)
        text = snap[r + s.ITEM_DETAIL_OFF_TEXT: r + s.ITEM_DETAIL_OFF_TEXT + clip]
        print(f"      text[{text_len}] (text_state={STATE.get(text_state)}): "
              f"{text.decode('ascii', 'replace')!r}")
    else:
        print(f"      text: none (text_state={STATE.get(text_state)} -- "
              f"{'KNOWN empty' if text_state == 2 else 'no long text captured'})")
mm.close()
