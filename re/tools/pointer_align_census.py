r"""List acclient.exe's signed pointer-alignment sites (issue #4059).

The 2015 client aligns its pack/unpack cursors with `ptr % 4` on a signed int. MSVC
compiles that to

    and r32, 0x80000003 ; jns L ; dec r32 ; or r32, -4 ; inc r32 ; L: je skip

which yields r-4 rather than r for an address at or above 0x80000000 with residue r. The
client is large-address aware, so on 64-bit Windows its buffers do land there: every
such alignment then moves the cursor 4 bytes too far. The bridge (bridge/src/
pointer_align_fix.cpp) rewrites the mask to 0x00000003 at each site this tool lists. That
is the same value for every operand below 2 GiB.

A site is the `and`, then (after at most one interleaved mov, push or pop of up to 5 bytes)
the sign fix-up on the same register, then (directly or after one `pop`) the `je` that skips
an already-aligned cursor and jumps past the padding it guards: `mov r2, 4 ; sub r2, rem`
(after at most one interleaved instruction of up to 4 bytes), or `sub cursor, rem ; add
cursor, 4`. A `% 4` whose result is used otherwise (a ring index, for one) is not an
alignment and is left out. pointer_align_fix.cpp checks every site against this same rule
before it patches any.

  py re\tools\pointer_align_census.py "C:\Turbine\Asheron's Call\acclient.exe"

Prints the site RVAs as the C++ initializer pointer_align_fix.cpp carries. Stdlib only.
"""
import struct
import sys

TAIL_GAP = 5
PAD_GAP = 4


def text_sections(image):
    """(rva, bytes) for each executable section of a PE image read from disk."""
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    if image[pe:pe + 4] != b"PE\0\0":
        sys.exit("not a PE image")
    count = struct.unpack_from("<H", image, pe + 6)[0]
    optional_size = struct.unpack_from("<H", image, pe + 20)[0]
    table = pe + 24 + optional_size
    for i in range(count):
        entry = table + i * 40
        virtual_size, rva, raw_size, raw = struct.unpack_from("<IIII", image, entry + 8)
        flags = struct.unpack_from("<I", image, entry + 36)[0]
        if flags & 0x20000000:
            yield rva, image[raw:raw + min(virtual_size, raw_size)]


def mask_register(code, at):
    """(register, instruction length) when `code[at:]` is `and r32, 0x80000003`."""
    if code[at] == 0x25 and code[at + 1:at + 5] == b"\x03\x00\x00\x80":
        return 0, 5
    if code[at] == 0x81 and 0xE0 <= code[at + 1] <= 0xE7 and code[at + 2:at + 6] == b"\x03\x00\x00\x80":
        return code[at + 1] - 0xE0, 6
    return None


def sign_tail(register):
    return bytes((0x79, 0x05, 0x48 + register, 0x83, 0xC8 + register, 0xFC, 0x40 + register))


def is_push_or_pop(opcode):
    return 0x50 <= opcode <= 0x5F


def is_move(opcode):
    return 0x88 <= opcode <= 0x8B


def padding_end(code, at, register):
    """Where the padding `code[at:]` computes from the remainder in `register` ends, or None."""
    for gap in range(PAD_GAP + 1):
        p = at + gap
        if 0xB8 <= code[p] <= 0xBF and code[p + 1:p + 5] == bytes((0x04, 0x00, 0x00, 0x00)):
            pad = code[p] - 0xB8
            if code[p + 5] == 0x2B and code[p + 6] == 0xC0 | pad << 3 | register:
                return p + 7
    if code[at] == 0x2B and code[at + 1] & 0xC7 == 0xC0 | register:
        cursor = code[at + 1] >> 3 & 7
        if code[at + 2:at + 5] == bytes((0x83, 0xC0 + cursor, 0x04)):
            return at + 5
    return None


def skips_padding(code, je, register):
    """Whether `code[je:]` is a `je rel8` that skips the padding computed after it."""
    if code[je] != 0x74:
        return False
    end = padding_end(code, je + 2, register)
    target = je + 2 + struct.unpack_from("<b", code, je + 1)[0]
    return end is not None and target >= end


def is_site(code, at):
    mask = mask_register(code, at)
    if not mask:
        return False
    register, length = mask
    tail = sign_tail(register)
    after_mask = at + length
    for gap in range(TAIL_GAP + 1):
        start = after_mask + gap
        if code[start:start + len(tail)] != tail:
            continue
        first = code[after_mask]
        keeps_flags = (gap == 0 or is_push_or_pop(first) or is_move(first)
                       or (first == 0x66 and is_move(code[after_mask + 1])))
        end = start + len(tail)
        skips = skips_padding(code, end, register) or (
            0x58 <= code[end] <= 0x5F and skips_padding(code, end + 1, register))
        return keeps_flags and skips
    return False


def sites(image):
    found = []
    for rva, code in text_sections(image):
        found.extend(rva + at for at in range(len(code) - 40) if is_site(code, at))
    return found


def main(path):
    with open(path, "rb") as f:
        found = sites(f.read())
    print(f"// {len(found)} sites")
    for i in range(0, len(found), 8):
        print("\t" + " ".join(f"0x{rva:06X}," for rva in found[i:i + 8]))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
