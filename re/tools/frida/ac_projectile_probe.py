#!/usr/bin/env python3
"""Diagnose why war-spell projectiles (Frost Bolt) don't despawn on collision in
Mattekar: walk CObjectMaint (the same hash the bridge walks) and, for every object,
log the events that would change its mirror lifecycle -- appear/disappear, cell -> 0,
and the PhysicsState draw bits (NODRAW 0x20, HIDDEN 0x4000) the bridge does NOT
currently publish. Cast Frost Bolt at a wall while this runs; watch what the
projectile object does the instant it hits.

Pure reads (safe live). Prereq: a character in-world.

  py ac_projectile_probe.py [--seconds 30]
"""
import argparse
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

JS = r"""
'use strict';
const base = Process.getModuleByName('acclient.exe').base;
const OBJMAINT = base.add(0x442adc);   // CObjectMaint* global (re/offsets/globals.md)
// HashBase layout + CPhysicsObj field offsets, identical to bridge/src/object_walk.cpp.
const OBJMAINT_TABLE = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16;
const N_NEXT = 4, N_ID = 8;
const P_CELL = 76, P_STATE = 168, P_ORIGIN = 132;
const NODRAW = 0x20, HIDDEN = 0x4000, EDGE_SLIDE = 0x400000;

function snapshot() {
    const out = {};
    try {
        const om = OBJMAINT.readPointer();
        if (om.isNull()) return out;
        const hb = om.add(OBJMAINT_TABLE);
        const ts = hb.add(HB_SIZE).readU32();
        if (ts === 0 || ts > 65536 || (ts & (ts - 1)) !== 0) return out;
        if (hb.add(HB_MASK).readU32() !== ts - 1) return out;
        const buckets = hb.add(HB_BUCKETS).readPointer();
        if (buckets.isNull()) return out;
        for (let i = 0; i < ts; i++) {
            let node = buckets.add(i * 4).readPointer();
            let guard = 0;
            while (!node.isNull() && guard++ < 2000) {
                const id = node.add(N_ID).readU32();
                const cell = node.add(P_CELL).readU32();
                const st = node.add(P_STATE).readU32();
                out[id >>> 0] = { cell: cell >>> 0, st: st >>> 0 };
                node = node.add(N_NEXT).readPointer();
            }
        }
    } catch (e) {}
    return out;
}

let prev = {};
function flagsStr(st) {
    const f = [];
    if (st & NODRAW) f.push('NODRAW');
    if (st & HIDDEN) f.push('HIDDEN');
    if (st & EDGE_SLIDE) f.push('MOVER');
    return f.length ? f.join('|') : '-';
}

rpc.exports = {
    poll() {
        const cur = snapshot();
        const events = [];
        // Track only non-player dynamic objects (projectiles live in the 0x5.. range too,
        // but so does the player; the caller filters the player id out).
        for (const idStr in cur) {
            const id = +idStr;
            const c = cur[id];
            const p = prev[id];
            if (!p) {
                events.push({ ev: 'APPEAR', id: id, cell: c.cell, flags: flagsStr(c.st), st: c.st });
            } else {
                if (p.cell !== 0 && c.cell === 0)
                    events.push({ ev: 'CELL->0', id: id, cell: c.cell, flags: flagsStr(c.st), st: c.st });
                if ((p.st & (NODRAW | HIDDEN)) === 0 && (c.st & (NODRAW | HIDDEN)) !== 0)
                    events.push({ ev: 'DRAW-OFF', id: id, cell: c.cell, flags: flagsStr(c.st), st: c.st });
                if ((p.st & (NODRAW | HIDDEN)) !== 0 && (c.st & (NODRAW | HIDDEN)) === 0)
                    events.push({ ev: 'DRAW-ON', id: id, cell: c.cell, flags: flagsStr(c.st), st: c.st });
            }
        }
        for (const idStr in prev) {
            if (!(idStr in cur))
                events.push({ ev: 'REMOVE', id: +idStr, cell: 0, flags: '-', st: 0 });
        }
        prev = cur;
        return events;
    }
};
send({ t: 'ready' });
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=int, default=30)
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(JS)
    sc.on("message", lambda mo, d: None)
    sc.load()
    print(f"watching CObjectMaint for {args.seconds}s -- cast Frost Bolt at a wall now.\n"
          f"(events: APPEAR/REMOVE, CELL->0 = left its cell, DRAW-OFF = NODRAW/HIDDEN set)",
          flush=True)
    t0 = time.time()
    while time.time() - t0 < args.seconds:
        for e in sc.exports_sync.poll():
            print(f"  {e['ev']:8} id=0x{e['id']:08X} cell=0x{e['cell']:08X} "
                  f"state=0x{e['st']:08X} [{e['flags']}]", flush=True)
        time.sleep(0.05)
    return 0


if __name__ == "__main__":
    sys.exit(main())
