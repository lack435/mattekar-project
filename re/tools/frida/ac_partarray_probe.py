r"""Live READ probe: dump a humanoid object's CPartArray to see how equipped armor +
skin/hair customization actually sit in memory (the ObjDesc, already APPLIED).

Unlike ac_objdesc_probe.py (which hooks the transient apply and needs objects to
re-create), this reads the composed state off objects ALREADY in the world -- exactly
what the bridge object walk must do. Pick a humanoid object id (setup 0x0200004E body)
from `mcp list_objects` and pass it.

Struct offsets (see re/offsets/objdesc-character-customization.md and the shop-signs
note): CObjectMaint table walk mirrors object_walk.cpp.
  CPhysicsObj+16   = part_array (CPartArray*)
  CPartArray+84    = setup (CSetup*)      +88 = num_parts   +92 = parts (CPhysicsPart**)  [verified]
  CPhysicsPart+20  = deg_level            +32 = gfxobj (CGfxObj**, per-degrade array)
  CPhysicsPart+196 = surfaces (CSurface**) +200 = original_palette_id  +216 = shiftPal  [verified]
  CGfxObj+40  = m_DID (0x01)   [LIVE-CONFIRMED 2026-07-02]
  CSetup+40   = m_DID (0x02), +56 = num_parts, +60 = parts (u32 default DID array)  [confirmed]
  (Derivation: Chorizite CPhysicsPart/DBObj field tables reconciled against the three
   verified palette anchors; sizeof(Position)=72, pos@48, draw_pos@120 -- the earlier
   +112/+120 guesses landed inside pos/draw_pos. See re/chorizite/physics-objects.md
   and re/offsets/objdesc-character-customization.md.)

Comparing each live part's gfxobj DID against the setup's default part DID reveals
AnimPartChange swaps (armor); a non-null shiftPal / shifted original_palette_id reveals
subpalette customization (skin/hair).

Usage:  py re/tools/frida/ac_partarray_probe.py 0x50000013 [0x8000031A ...]
"""
import json
import os
import sys

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "partarray_capture.jsonl")

SCRIPT = r"""
const BASE = ptr('0x400000');
const OBJMAINT_GLOBAL = BASE.add(0x442adc);  // holds CObjectMaint* (deref it)
const T_OFF = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16, NODE_NEXT = 4, NODE_ID = 8;

function findObj(targetId) {
    // CObjectMaint.object_table (HashBase) bucket walk, mirroring object_walk.cpp exactly:
    // deref the global -> CObjectMaint; table @ +132; size @ +16, mask @ +4, buckets @ +12.
    // The bucket entry IS the CPhysicsObj (hash linkage in its leading fields: next @ +4,
    // id @ +8), so physics fields read directly off `node` (part_array @ +16).
    const objMaint = OBJMAINT_GLOBAL.readPointer();
    if (objMaint.isNull()) return null;
    const hb = objMaint.add(T_OFF);
    const ts = hb.add(HB_SIZE).readU32();
    if (ts === 0 || ts > 65536 || (ts & (ts - 1)) !== 0) return null;
    const buckets = hb.add(HB_BUCKETS).readPointer();
    if (buckets.isNull()) return null;
    for (let i = 0; i < ts; i++) {
        let node = buckets.add(i * 4).readPointer();
        let guard = 0;
        while (!node.isNull() && guard++ < 2000) {
            if (node.add(NODE_ID).readU32() === targetId >>> 0) return node;
            node = node.add(NODE_NEXT).readPointer();
        }
    }
    return null;
}

function u32(p, off) { try { return p.add(off).readU32(); } catch (e) { return 0; } }
function ptrAt(p, off) { try { return p.add(off).readPointer(); } catch (e) { return ptr(0); } }

rpc.exports = {
    dump(targetId) {
        const obj = findObj(targetId);
        if (obj === null || obj.isNull()) return { error: 'not found', id: '0x' + (targetId>>>0).toString(16) };
        const pa = ptrAt(obj, 16);
        if (pa.isNull()) return { error: 'no part_array' };
        const setup = ptrAt(pa, 84);
        const numParts = u32(pa, 88);
        const partsArr = ptrAt(pa, 92);
        // CSetup (DBObj-derived, LIVE-CONFIRMED 2026-07-02): m_DID @ +40 (0x02 DID),
        // num_parts @ +56, parts @ +60 (u32 array of DEFAULT unclothed gfxobj DIDs).
        const setupDid = setup.isNull() ? 0 : u32(setup, 40);
        const setupNum = setup.isNull() ? 0 : u32(setup, 56);
        const setupParts = setup.isNull() ? ptr(0) : ptrAt(setup, 60);

        const parts = [];
        for (let i = 0; i < numParts && i < 64; i++) {
            const part = partsArr.add(i * 4).readPointer();
            if (part.isNull()) { parts.push({ i: i, null: true }); continue; }
            const degLevel = u32(part, 20);
            const gfxArr = ptrAt(part, 32);             // CGfxObj** (per-degrade array)
            const gfx0 = gfxArr.isNull() ? ptr(0) : ptrAt(gfxArr, degLevel * 4);
            // CGfxObj m_DID @ +40 (DBObj header; LIVE-CONFIRMED: all 34 parts read
            // valid 0x01 DIDs, distinct per character on armor slots).
            const liveDid = gfx0.isNull() ? 0 : u32(gfx0, 40);
            const defDid = (!setupParts.isNull() && i < setupNum) ? u32(setupParts, i * 4) : 0;
            const origPal = u32(part, 200);
            const shiftPal = ptrAt(part, 216);
            parts.push({
                i: i,
                deg_level: degLevel,
                live_gfx_did: '0x' + (liveDid>>>0).toString(16),
                default_gfx_did: '0x' + (defDid>>>0).toString(16),
                swapped: liveDid !== defDid,             // == an applied AnimPartChange
                orig_palette_id: '0x' + (origPal>>>0).toString(16),
                shift_pal: shiftPal.isNull() ? null : shiftPal.toString(),
            });
        }
        return {
            id: '0x' + (targetId>>>0).toString(16),
            setup_did: '0x' + (setupDid>>>0).toString(16),
            setup_num_parts: setupNum,
            live_num_parts: numParts,
            swaps: parts.filter(p => p.swapped).length,
            parts: parts,
        };
    }
};
"""


def main():
    ids = [int(a, 16) for a in sys.argv[1:]] or [0x50000013]
    session = ac_frida_target.attach()
    script = session.create_script(SCRIPT)
    script.on("message", lambda m, d: print("MSG", m) if m.get("type") != "send" else None)
    script.load()
    results = []
    for oid in ids:
        r = script.exports_sync.dump(oid)
        results.append(r)
        print(json.dumps(r, indent=2), flush=True)
    with open(OUT, "w") as f:
        for r in results:
            f.write(json.dumps(r) + "\n")
    print(f"-> {OUT}", flush=True)
    session.detach()


if __name__ == "__main__":
    main()
