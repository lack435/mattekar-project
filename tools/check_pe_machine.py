#!/usr/bin/env python3
"""Verify a PE file's machine type.

Usage: check_pe_machine.py <pe-file> <expected-machine-hex>

Reads the COFF header machine field (at e_lfanew + 4) and compares it to the
expected value. Used by CI to prove the built bridge DLL is 32-bit x86
(0x14C) -- the replacement for the old inline PowerShell check, so the
Windows CI jobs need no PowerShell (and no execution-policy tweak on the
self-hosted runner). Common machine values: 0x14C x86, 0x8664 x64.

Exit status is 0 when the machine matches, 1 on mismatch or a missing/short
file, 2 on bad arguments.
"""
import sys


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: check_pe_machine.py <pe-file> <expected-machine-hex>\n")
        return 2
    path, expected_hex = argv[1], argv[2]
    try:
        expected = int(expected_hex, 16)
    except ValueError:
        sys.stderr.write("bad expected machine value: {}\n".format(expected_hex))
        return 2

    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as exc:
        sys.stderr.write("cannot read {}: {}\n".format(path, exc))
        return 1

    # DOS header holds e_lfanew (offset of the PE header) at 0x3C; the COFF
    # machine field is the first 2 bytes after the 4-byte "PE\0\0" signature.
    if len(data) < 0x40:
        sys.stderr.write("{}: too small to be a PE file\n".format(path))
        return 1
    pe = int.from_bytes(data[0x3C:0x40], "little")
    if len(data) < pe + 6:
        sys.stderr.write("{}: truncated PE header\n".format(path))
        return 1
    machine = int.from_bytes(data[pe + 4:pe + 6], "little")

    if machine != expected:
        sys.stderr.write("{}: expected machine 0x{:X}, got 0x{:X}\n".format(path, expected, machine))
        return 1
    print("OK: {} machine is 0x{:X}".format(path, machine))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
