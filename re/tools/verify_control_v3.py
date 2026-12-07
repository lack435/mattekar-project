r"""Verify a v3 terrain_control.bin is LOSSLESS against a v2 baseline.

The v3 format (datpipe TerrainWorld.cs) stores each landblock's idx/wt RG control
planes either as a uniform constant (kind 0) or a zlib-compressed payload (kind 1).
This reconstructs every v3 record's full planes and byte-compares them with the v2
blob's fixed-stride records -- proving the shrink changed the encoding, not the data.

  py re\tools\verify_control_v3.py <v2.bin> <v3.bin>

Exit 0 = every landblock byte-identical; 1 = any mismatch (details printed).
"""
import struct
import sys
import zlib


def read_header(f):
    magic, ver, res, count = struct.unpack("<4sIHI", f.read(14))
    if magic != b"ACTC":
        sys.exit(f"{f.name}: bad magic {magic!r}")
    return ver, res, count


def main(v2_path, v3_path):
    f2 = open(v2_path, "rb")
    f3 = open(v3_path, "rb")
    ver2, res2, count2 = read_header(f2)
    ver3, res3, count3 = read_header(f3)
    if ver2 != 2 or ver3 != 3:
        sys.exit(f"expected v2 + v3, got v{ver2} + v{ver3}")
    if res2 != res3 or count2 != count3:
        sys.exit(f"res/count mismatch: v2 {res2}/{count2} vs v3 {res3}/{count3}")

    plane = res2 * res2 * 2                    # one RG plane (idx or wt)
    rec2 = 2 + plane * 2                       # v2 record: word u16 + idx + wt
    index = f3.read(count3 * 20)               # v3 index directly follows the header
    uniform = mismatches = 0

    for i in range(count3):
        e = index[i * 20:(i + 1) * 20]
        word3, kind = struct.unpack_from("<HB", e)
        u = e[4:8]
        comp_len, offset = struct.unpack_from("<IQ", e, 8)

        f2.seek(14 + i * rec2)
        r2 = f2.read(rec2)
        (word2,) = struct.unpack_from("<H", r2)
        if word2 != word3:
            print(f"record {i}: word mismatch v2 0x{word2:04X} vs v3 0x{word3:04X}")
            mismatches += 1
            continue
        v2_planes = r2[2:]

        if kind == 0:
            uniform += 1
            v3_planes = bytes(u[0:2]) * (res3 * res3) + bytes(u[2:4]) * (res3 * res3)
        elif kind == 1:
            f3.seek(offset)
            v3_planes = zlib.decompress(f3.read(comp_len))
            if len(v3_planes) != plane * 2:
                print(f"0x{word3:04X}: inflated to {len(v3_planes)} bytes, want {plane * 2}")
                mismatches += 1
                continue
        else:
            print(f"0x{word3:04X}: unknown kind {kind}")
            mismatches += 1
            continue

        if v3_planes != v2_planes:
            print(f"0x{word3:04X}: planes differ (kind {kind})")
            mismatches += 1
        if (i + 1) % 10000 == 0:
            print(f"  {i + 1:,}/{count3:,} checked ({uniform:,} uniform, {mismatches} bad)")

    print(f"done: {count3:,} landblocks, {uniform:,} uniform ({uniform / count3:.0%}), "
          f"{mismatches} mismatch(es)")
    return 1 if mismatches else 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1], sys.argv[2]))
