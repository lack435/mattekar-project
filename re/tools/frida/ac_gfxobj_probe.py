r"""Live READ probe: hexdump a CGfxObj and a shiftPal Palette off a clothed humanoid,
to close the two RE gaps for armor + customization (see
re/offsets/objdesc-character-customization.md, now resolved under "Part layout"):

  1. WHERE is the CGfxObj's 0x01 gfxobj DID? (reading +4/+8 gave non-DID values)
  2. HOW does a shiftPal Palette store its applied colors? (0x04 DID + color array?)

Walks the same CObjectMaint table as ac_partarray_probe.py, finds the first part with a
non-null gfxobj and the first with a non-null shiftPal, and hexdumps each object 0x40
bytes so the id/color fields can be located. Scans the CGfxObj's first 16 dwords for any
0x01xxxxxx value (a plausible gfxobj DID) and the palette's for any 0x04xxxxxx.

Usage:  py re/tools/frida/ac_gfxobj_probe.py 0x8000031A
"""
import json
import os
import sys

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gfxobj_capture.jsonl")

SCRIPT = r"""
const BASE = ptr('0x400000');
const OBJMAINT_GLOBAL = BASE.add(0x442adc);
const T_OFF = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16, NODE_NEXT = 4, NODE_ID = 8;

function findObj(targetId) {
    const om = OBJMAINT_GLOBAL.readPointer();
    if (om.isNull()) return null;
    const hb = om.add(T_OFF);
    const ts = hb.add(HB_SIZE).readU32();
    if (ts === 0 || ts > 65536 || (ts & (ts - 1)) !== 0) return null;
    const buckets = hb.add(HB_BUCKETS).readPointer();
    if (buckets.isNull()) return null;
    for (let i = 0; i < ts; i++) {
        let node = buckets.add(i * 4).readPointer();
        let g = 0;
        while (!node.isNull() && g++ < 2000) {
            if (node.add(NODE_ID).readU32() === targetId >>> 0) return node;
            node = node.add(NODE_NEXT).readPointer();
        }
    }
    return null;
}

function scan(p, n, hiByte) {
    // report dwords whose high byte == hiByte (0x01 gfxobj DID / 0x04 palette DID)
    const hits = [];
    for (let i = 0; i < n; i++) {
        let v = 0; try { v = p.add(i * 4).readU32(); } catch (e) { break; }
        if ((v >>> 24) === hiByte) hits.push({ off: i * 4, val: '0x' + v.toString(16) });
    }
    return hits;
}
function dump(p, len) { try { return hexdump(p, { length: len, header: false, ansi: false }); } catch (e) { return 'read-fail'; } }

rpc.exports = {
    probe(targetId) {
        const obj = findObj(targetId);
        if (obj === null || obj.isNull()) return { error: 'not found' };
        const pa = obj.add(16).readPointer();
        const num = pa.add(88).readU32();
        const parts = pa.add(92).readPointer();
        const out = { id: '0x' + (targetId>>>0).toString(16), num_parts: num };

        // Dump part 0's struct region around the gfxobj field (+112) to nail the layout;
        // the palette anchor (+196/+200/+216) is already validated, so this locates gfxobj.
        const p0 = parts.readPointer();
        if (!p0.isNull()) {
            out.part0_region = { base: p0.toString(), hex_100_140: dump(p0.add(100), 0x40) };
            // Scan the whole part struct for any dword pointing at a heap object whose own
            // +4/+8 or +0 looks like a 0x01 DID (the CGfxObj via the degrade array).
            const arrHits = [];
            for (let off = 104; off <= 120; off += 4) {
                const cand = p0.add(off).readPointer();
                if (cand.isNull()) continue;
                const g0 = (() => { try { return cand.readPointer(); } catch (e) { return ptr(0); } })();
                if (!g0.isNull()) arrHits.push({ off: off, arr: cand.toString(), g0: g0.toString(),
                    g0_scan01: scan(g0, 16, 0x01), g0_hex: dump(g0, 0x20) });
            }
            out.gfx_array_probe = arrHits;
        }
        for (let i = 0; i < num && i < 64; i++) {
            const part = parts.add(i * 4).readPointer();
            if (part.isNull()) continue;
            const gfxArr = part.add(112).readPointer();
            const gfx0 = gfxArr.isNull() ? ptr(0) : gfxArr.readPointer();
            if (!out.gfxobj && !gfx0.isNull()) {
                out.gfxobj = {
                    part: i, ptr: gfx0.toString(),
                    hex: dump(gfx0, 0x40),
                    did01_candidates: scan(gfx0, 16, 0x01),
                };
            }
            const shiftPal = part.add(216).readPointer();
            if (!out.palette && !shiftPal.isNull()) {
                out.palette = {
                    part: i, ptr: shiftPal.toString(),
                    orig_pal: '0x' + part.add(200).readU32().toString(16),
                    hex: dump(shiftPal, 0x40),
                    did04_candidates: scan(shiftPal, 16, 0x04),
                };
            }
            if (out.gfxobj && out.palette) break;
        }
        return out;
    }
};
"""


def main():
    oid = int(sys.argv[1], 16) if len(sys.argv) > 1 else 0x8000031A
    session = ac_frida_target.attach()
    script = session.create_script(SCRIPT)
    script.on("message", lambda m, d: print("MSG", m) if m.get("type") != "send" else None)
    script.load()
    r = script.exports_sync.probe(oid)
    print(json.dumps(r, indent=2), flush=True)
    with open(OUT, "w") as f:
        f.write(json.dumps(r) + "\n")
    print(f"-> {OUT}", flush=True)
    session.detach()


if __name__ == "__main__":
    main()
