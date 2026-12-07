#!/usr/bin/env python3
"""Read the AcOverlay channel (protocol v16) from the bridge shared memory and dump
it to a BMP -- verifies the bridge's Decal overlay capture (ADR 0008 B1a/B1b).

Usage: python overlay_read.py [--out overlay.bmp]
"""
import argparse
import ctypes
import mmap
import struct
import sys
from ctypes import wintypes
from pathlib import Path

# The protocol version (the section name embeds it) comes from stack/protocol_layout.py, the one
# Python copy of AC_BRIDGE_PROTOCOL_VERSION; the harness mirror-checks it against the header.
_STACK = str(Path(__file__).resolve().parents[2] / "stack")
if _STACK not in sys.path:
    sys.path.append(_STACK)
from protocol_layout import LAYOUT_VERSION as PROTOCOL_VERSION  # noqa: E402
NAMES = [f"Global\\AC1Bridge.State.v{PROTOCOL_VERSION}", f"Local\\AC1Bridge.State.v{PROTOCOL_VERSION}"]

# Layout (must match ac_bridge_protocol.h). Overlay is appended after control + 2 frames
# + input + debug.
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
OVERLAY_OFF = CONTROL + 2 * FRAME + INPUT + DEBUG
OVL_MAX_BYTES = 1920 * 1080 * 4
TOTAL = OVERLAY_OFF + 32 + OVL_MAX_BYTES
AC_OVERLAY_PRESENT = 1
AC_OVERLAY_PREMULTIPLIED = 2


def write_bmp(path, w, h, pitch, data):
    row = w * 4
    rows = [data[y * pitch: y * pitch + row] for y in range(h)]
    pixels = b"".join(reversed(rows))  # BMP bottom-up
    fh = struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
    ih = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, len(pixels), 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(fh); f.write(ih); f.write(pixels)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="overlay.bmp")
    args = ap.parse_args()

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

    magic, version = struct.unpack_from("<2I", mm, 0)
    seq, w, h_, pitch, fmt, flags = struct.unpack_from("<6I", mm, OVERLAY_OFF)
    print(f"section={name} version={version}")
    print(f"overlay: seq={seq} {w}x{h_} pitch={pitch} fmt={fmt} flags=0x{flags:x} "
          f"present={'yes' if flags & AC_OVERLAY_PRESENT else 'no'} "
          f"premultiplied={'yes' if flags & AC_OVERLAY_PREMULTIPLIED else 'no'}")
    if not (flags & AC_OVERLAY_PRESENT) or w == 0 or h_ == 0:
        print("no overlay published yet"); return
    need = pitch * h_
    if need > OVL_MAX_BYTES:
        sys.exit("overlay bytes exceed max")
    data = mm[OVERLAY_OFF + 32: OVERLAY_OFF + 32 + need]
    # Alpha histogram -- B1b wants MID-RANGE alpha (real translucency), not just 0/255.
    # Extract the alpha plane once and count at C speed (bytes.count) rather than a
    # ~2M-iteration Python loop per max-res frame.
    alpha = data[3::4]
    total = len(alpha)
    zero = alpha.count(0)
    full = alpha.count(255)
    mid = total - zero - full
    pct = (100.0 * mid / total) if total else 0.0
    print(f"pixels: {need} bytes; alpha: zero={zero} full={full} mid={mid} "
          f"({pct:.1f}% mid-range of {total})")
    write_bmp(args.out, w, h_, pitch, data)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    sys.exit(main())
