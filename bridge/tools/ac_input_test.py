#!/usr/bin/env python3
"""Simulate the UE writer: write AcInput into the bridge shared region and watch the
player move. Validates the bridge's input-apply path end to end (UE -> shmem ->
bridge -> ACCmdInterp::SetMotion).

Requires the bridge injected and a character in-world.

  python ac_input_test.py            # walk forward 2s, then stop
  python ac_input_test.py turnR 1.5  # turn right 1.5s
  python ac_input_test.py nod 1.0    # publish one one-shot animation emote
  python ac_input_test.py cast 4 0x6 # publish one one-shot spell cast (spell id 0x6)
"""
import ctypes
import atexit
import mmap
import os
import struct
import sys
import time
from ctypes import wintypes

# Layout comes from shmem_read.py (same dir) -- the ONE maintained python mirror of
# ac_bridge_protocol.h -- so this tool can never drift on its own again. (It did:
# it froze at v9's 76-byte objects / 72-byte header while the contract moved on,
# and a wrong stride here lands INPUT_OFF inside a frame's object array, where
# write_input() silently no-ops -- or scribbles on object state.)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shmem_read import (NAMES, MAGIC, PROTOCOL_VERSION, CONTROL_SIZE, FRAME_HDR,
                        FRAME_SIZE, OBJ_SIZE, INPUT_OFF, TOTAL)

AC_INPUT_ENABLED = 1
INPUT_MUTEX_NAMES = ("Global\\AC1Bridge.InputMutex", "Local\\AC1Bridge.InputMutex")
_input_mutex = None
BTN = {"fwd": 1 << 0, "back": 1 << 1, "turnL": 1 << 2, "turnR": 1 << 3,
       "strafeL": 1 << 4, "strafeR": 1 << 5, "run": 1 << 6, "jump": 1 << 7,
       "attack": 1 << 8, "combat": 1 << 9}
EMOTE = {"nod": 0x13000083, "cheer": 0x1300004C, "laugh": 0x13000080}
# `cast <hold> <spell_id>`: publish one one-shot spell request through the v26 channel.
# The SERVER accepts a cast only from a settled MAGIC stance -- set that up first (this
# tool only publishes the request; it does not manage stance).
CAST = "cast"
# attack is charge/release + needs the MELEE stance to settle first (~2s), so HOLD it
# several seconds: e.g. `python ac_input_test.py attack 4`. Select a target first (via the
# use/select channel) or the client refuses the attack. `combat` toggles draw/sheathe (edge).


def open_rw():
    global _input_mutex
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    k32.CreateMutexW.restype = wintypes.HANDLE
    k32.CreateMutexW.argtypes = (ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR)
    k32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    k32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
    k32.CloseHandle.argtypes = (wintypes.HANDLE,)
    h, name = None, None
    for n in NAMES:
        h = k32.OpenFileMappingW(0x0002, False, n)  # FILE_MAP_WRITE
        if h:
            name = n
            break
    if not h:
        sys.exit(f"shared memory {NAMES} not found (bridge injected? in-world?)")
    mutex_name = INPUT_MUTEX_NAMES[0] if name.startswith("Global\\") else INPUT_MUTEX_NAMES[1]
    mutex = k32.CreateMutexW(None, False, mutex_name)
    if not mutex:
        k32.CloseHandle(h)
        sys.exit(f"could not open input-writer mutex {mutex_name}")
    wait = k32.WaitForSingleObject(mutex, 5000)
    if wait not in (0, 0x80):
        k32.CloseHandle(mutex)
        k32.CloseHandle(h)
        sys.exit(f"input-writer mutex {mutex_name} is busy; refusing to race another writer")
    _input_mutex = mutex

    def release_mutex():
        global _input_mutex
        if _input_mutex:
            k32.ReleaseMutex(_input_mutex)
            k32.CloseHandle(_input_mutex)
            _input_mutex = None

    atexit.register(release_mutex)
    # Hold the probe handle open across the mmap so the writer-created section can't
    # be destroyed-and-recreated in between (ACCESS_WRITE mmap would otherwise CREATE
    # a fresh section and starve a restarting bridge -- same hazard the read tools guard).
    try:
        mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_WRITE)
    finally:
        k32.CloseHandle(h)
    return mm


def player_pos(mm):
    (active,) = struct.unpack_from("<I", mm, 8)
    base = CONTROL_SIZE + (active & 1) * FRAME_SIZE
    count, player = struct.unpack_from("<2I", mm, base + 4)
    for i in range(count):
        off = base + FRAME_HDR + i * OBJ_SIZE
        (oid,) = struct.unpack_from("<I", mm, off)
        if oid == player:
            return struct.unpack_from("<3f", mm, off + 16)
    return None


def write_input(mm, buttons, seq):
    # Keep ENABLED set even when buttons==0 so the bridge's release phase is driven by
    # the held state (buttons), not by toggling the enable gate.
    struct.pack_into("<3I", mm, INPUT_OFF, seq, AC_INPUT_ENABLED, buttons)


def select_target(mm, iid, use_seq):
    # Simulate UE's SELECT command: write use_object_iid + use_verb(SELECT=1), then bump
    # use_seq (the bridge edge-detects the change and calls SetSelectedObject). Layout:
    # use_object_iid@+20, use_seq@+24, use_verb@+28 (see AcInput in ac_bridge_protocol.h).
    struct.pack_into("<I", mm, INPUT_OFF + 20, iid)   # use_object_iid
    struct.pack_into("<I", mm, INPUT_OFF + 28, 1)     # use_verb = AC_USE_VERB_SELECT
    struct.pack_into("<I", mm, INPUT_OFF + 24, use_seq)  # bump use_seq last (publishes)


def request_animation_emote(mm, motion):
    (cur_seq,) = struct.unpack_from("<I", mm, INPUT_OFF + 44)
    struct.pack_into("<I", mm, INPUT_OFF + 40, motion)
    struct.pack_into("<I", mm, INPUT_OFF + 44, (cur_seq + 1) & 0xFFFFFFFF)


def request_spell_cast(mm, spell_id):
    # v34 publishes the adjacent v26 spell/counter fields as one aligned 64-bit pair.
    (cur_seq,) = struct.unpack_from("<I", mm, INPUT_OFF + 52)
    seq = (cur_seq + 1) & 0xFFFFFFFF
    struct.pack_into("<Q", mm, INPUT_OFF + 48, (seq << 32) | (spell_id & 0xFFFFFFFF))


def main():
    name = sys.argv[1] if len(sys.argv) > 1 else "fwd"
    hold = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
    # optional 3rd arg: a target iid to SELECT before the button loop (for `attack`), or the
    # spell id to cast (for `cast`).
    third = None
    if len(sys.argv) > 3:
        third = int(sys.argv[3], 16) if sys.argv[3].lower().startswith("0x") else int(sys.argv[3])
    if name not in BTN and name not in EMOTE and name != CAST:
        sys.exit(f"unknown action {name}; choose from {list(BTN) + list(EMOTE) + [CAST]}")
    if name == CAST and not third:
        sys.exit("cast requires a nonzero spell id: python ac_input_test.py cast <hold> <spell_id>")
    target = third if name != CAST else None
    btn = BTN.get(name, 0)

    mm = open_rw()
    # A WRITER must refuse on contract drift -- a wrong stride writes into the
    # object array instead of the input block. Readers may warn; this exits.
    magic, version = struct.unpack_from("<2I", mm, 0)
    if magic != MAGIC:
        sys.exit("magic mismatch -- bridge not initialized yet?")
    if version != PROTOCOL_VERSION:
        sys.exit(f"protocol drift: bridge publishes v{version}, this tool expects "
                 f"v{PROTOCOL_VERSION} -- refusing to write at a guessed offset")
    p0 = player_pos(mm)
    print(f"player origin before: {p0}")

    seq = 1
    # Prime: heartbeat ENABLED (buttons=0) first so the bridge latches the current use_seq
    # (0) as its baseline. If we selected BEFORE enabling, the bridge would latch use_seq=1
    # on its first enabled frame and never see the change -> no select fires.
    for _ in range(20):
        write_input(mm, 0, seq); seq += 1
        time.sleep(1 / 120)

    if name in EMOTE:
        print(f"publishing one-shot '{name}' via animation-emote sequence channel...")
        request_animation_emote(mm, EMOTE[name])
        t_end = time.time() + hold
        while time.time() < t_end:
            write_input(mm, 0, seq); seq += 1
            time.sleep(1 / 120)
        print("one-shot published; no release command sent")
        mm.close()
        return

    if name == CAST:
        print(f"publishing one-shot cast spell=0x{third:08X} via magic-cast sequence channel...")
        print("  (server accepts only from a settled MAGIC stance; this only requests the cast)")
        request_spell_cast(mm, third)
        t_end = time.time() + hold
        while time.time() < t_end:
            write_input(mm, 0, seq); seq += 1
            time.sleep(1 / 120)
        print("one-shot published; no release command sent")
        mm.close()
        return

    if target is not None:
        # use_seq persists in the section across runs, so bump the CURRENT value (not a
        # hardcoded 1) or a repeat run writes an unchanged use_seq and no select fires.
        (cur_use_seq,) = struct.unpack_from("<I", mm, INPUT_OFF + 24)
        print(f"selecting target 0x{target:08X} (use channel, use_seq {cur_use_seq}->{cur_use_seq+1}) ...")
        select_target(mm, target, cur_use_seq + 1)
        for _ in range(30):           # keep the heartbeat alive so the bridge processes it
            write_input(mm, 0, seq); seq += 1
            time.sleep(1 / 120)

    # hold the button, heartbeating ~120 Hz
    print(f"\nholding '{name}' for {hold}s via shmem...")
    t_end = time.time() + hold
    last_print = 0.0
    while time.time() < t_end:
        write_input(mm, btn, seq); seq += 1
        time.sleep(1 / 120)
        if time.time() - last_print >= 0.25:
            last_print = time.time()
            pi = player_pos(mm)
            d = (sum((a - b) ** 2 for a, b in zip(p0, pi))) ** 0.5 if pi and p0 else 0
            print(f"  origin={tuple(round(v,2) for v in pi)} moved={d:.3f}")

    # release: buttons=0, keep heartbeating briefly so the bridge issues SetMotion(off)
    print("releasing (buttons=0)...")
    for _ in range(30):
        write_input(mm, 0, seq); seq += 1
        time.sleep(1 / 120)

    p1 = player_pos(mm)
    moved = (sum((a - b) ** 2 for a, b in zip(p0, p1))) ** 0.5 if p1 and p0 else 0
    print(f"\nplayer origin after: {p1}  TOTAL moved={moved:.3f}")
    print("*** BRIDGE INPUT-APPLY WORKS ***" if moved > 0.3 else "no movement -- check bridge/instance")
    mm.close()


if __name__ == "__main__":
    main()
