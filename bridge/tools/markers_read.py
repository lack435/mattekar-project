#!/usr/bin/env python3
"""Read the AcMarkers channel (protocol v17) from the bridge shared memory and print the live
D3DService world markers -- verifies the bridge's marker interception (ADR 0008 B2b).

Usage: python markers_read.py [--watch]
"""
import argparse
import ctypes
import mmap
import struct
import sys
import time
from ctypes import wintypes
from pathlib import Path

# The protocol version (the section name embeds it) comes from stack/protocol_layout.py, the one
# Python copy of AC_BRIDGE_PROTOCOL_VERSION; the harness mirror-checks it against the header.
_STACK = str(Path(__file__).resolve().parents[2] / "stack")
if _STACK not in sys.path:
    sys.path.append(_STACK)
from protocol_layout import LAYOUT_VERSION as PROTOCOL_VERSION  # noqa: E402
NAMES = [f"Global\\AC1Bridge.State.v{PROTOCOL_VERSION}", f"Local\\AC1Bridge.State.v{PROTOCOL_VERSION}"]

# Layout must match ac_bridge_protocol.h. Markers channel is appended after control + 2 frames
# + input + debug + overlay.
OBJ, MAXO = 128, 8192
RADAR = 32 + 108 * 512
WEATHER = 48
PARTICLES = 72 + 20 * MAXO + 184 * 2048
PARTICLE_VISUALS = 24 + 28 * 2048 + 72 * 32768
PARTICLE_CELLS = 16 + 8 * 8192
SKY = 16 + 16 * 8  # AcSky: header(16) + AcCelestialBody[8]*16 (v94, #1437)
FRAME = (128 + OBJ * MAXO + 12 * MAXO + 24 * MAXO + 12 * 2048 +
         (8 + 4 * 2048) * 256 + RADAR + WEATHER + PARTICLES
         + PARTICLE_VISUALS + PARTICLE_CELLS + SKY)  # v87 cells; v94 AcSky (#1437)
CONTROL, INPUT, DEBUG = 32, 2152, 96  # AcInput v110 (must match shmem_read.INPUT_SIZE)
OVL_MAX_BYTES = 1920 * 1080 * 4
OVERLAY = 32 + OVL_MAX_BYTES
MARKERS_OFF = CONTROL + 2 * FRAME + INPUT + DEBUG + OVERLAY
MAX_MARKERS = 256
MARKER_SZ = 152
TEXT_MAX = 64
TOTAL = MARKERS_OFF + 16 + MARKER_SZ * MAX_MARKERS

ANCHOR = {0: "none", 1: "object", 2: "coords"}
ORIENT = {0: "none", 1: "camera", 2: "player", 3: "object", 4: "coords"}
VISUAL = {0: "none", 1: "shape", 2: "icon", 3: "text", 4: "pointer"}
SHAPE = {0: "HArrow", 1: "VArrow", 2: "Ring", 3: "Cylinder", 4: "Sphere", 5: "Cube", 6: "TiltedCube"}


def open_shmem():
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    h = name = None
    for n in NAMES:
        h = k32.OpenFileMappingW(0x0004, False, n)  # FILE_MAP_READ
        if h:
            name = n; break
    if not h:
        sys.exit(f"shared memory {NAMES} not found (bridge injected + in-world?)")
    try:
        mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_READ)
    finally:
        k32.CloseHandle(h)
    return name, mm


def dump(mm):
    magic, version = struct.unpack_from("<2I", mm, 0)
    seq, count = struct.unpack_from("<2I", mm, MARKERS_OFF)
    print(f"version={version}  markers: seq={seq} count={count}")
    if seq & 1:
        print("  (writer mid-update; retry)"); return
    for i in range(min(count, MAX_MARKERS)):
        o = MARKERS_OFF + 16 + i * MARKER_SZ
        (mid, flags, ak, aguid) = struct.unpack_from("<4I", mm, o)
        acoords = struct.unpack_from("<3f", mm, o + 16)
        afrac = struct.unpack_from("<f", mm, o + 28)[0]
        aoff = struct.unpack_from("<3f", mm, o + 32)
        (ok, oguid) = struct.unpack_from("<2I", mm, o + 44)
        ocoords = struct.unpack_from("<3f", mm, o + 52)
        ofrac = struct.unpack_from("<f", mm, o + 64)[0]
        (vk, shape, color, color2) = struct.unpack_from("<4I", mm, o + 68)
        scale = struct.unpack_from("<f", mm, o + 84)[0]
        text = mm[o + 88:o + 88 + TEXT_MAX].split(b"\x00", 1)[0].decode("utf-8", "replace")
        vis = "VIS" if flags & 1 else "hid"
        tilt = " tilt" if flags & 2 else ""
        anchor = f"obj=0x{aguid:08x}" if ak == 1 else (f"coords=({acoords[0]:.1f},{acoords[1]:.1f},{acoords[2]:.1f})" if ak == 2 else "-")
        orient = f"obj=0x{oguid:08x}" if ok == 3 else (f"coords=({ocoords[0]:.1f},{ocoords[1]:.1f},{ocoords[2]:.1f})" if ok == 4 else ORIENT.get(ok, ok))
        v = VISUAL.get(vk, vk)
        vdet = SHAPE.get(shape, f"#{shape}") if vk == 1 else (f"icon={shape}" if vk == 2 else (f'"{text}"' if vk == 3 else ""))
        print(f"  [{i:3d}] id=0x{mid:08x} {vis}{tilt} {v}({vdet}) color=0x{color:08x} scale={scale:.2f} "
              f"anchor[{ANCHOR.get(ak,ak)} {anchor} frac={afrac:.2f}] orient[{ORIENT.get(ok,ok)} {orient}]")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--watch", action="store_true", help="poll every 0.5s")
    args = ap.parse_args()
    name, mm = open_shmem()
    print(f"section={name}")
    if not args.watch:
        dump(mm); return
    try:
        while True:
            print("---"); dump(mm); time.sleep(0.5)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    sys.exit(main())
