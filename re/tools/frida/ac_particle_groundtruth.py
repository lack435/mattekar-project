#!/usr/bin/env python3
"""Ground-truth the client's particle placement: hook Particle::Update (RVA 0x11CDC0)
and log the world (cell-local) position the client computes for each particle part,
filtered by ParticleType. Fire an effect (ac_playscript_fire.py) while this runs and
compare the logged positions against UE's ac.DumpParticles output.

Motivating case: the Focus Self buff (script 0x3300068F) implode sparkles (type 7)
render as a symmetric ellipsoid around the object origin in our ACE-derived port, but
the real client clusters them differently -- so the ACE port diverges from acclient
and the true math must be measured, not read from ACE.

Particle::Update signature (ACE mirror): thiscall
  int Particle::Update(ParticleType type, BOOL persistent, CPhysicsPart* part, Frame* parent)

The CPhysicsPart position-origin offset is auto-verified at attach: candidates are
checked against the player's live origin (a freshly placed particle part sits within
~10m of its parent object).

  py ac_particle_groundtruth.py [--type 7] [--seconds 15]
"""
import argparse
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

JS = r"""
'use strict';
const base = Process.getModuleByName('acclient.exe').base;
const UPDATE = base.add(0x11CDC0);        // Particle::Update
const PLAYER_GLOBAL = base.add(0x444D68); // CPhysicsObj**
const PHYS_ORIGIN = 132;                  // CPhysicsObj Position.Frame.origin (live-verified)

let wantType = -1;
const rows = [];

function playerOrigin() {
    const p = PLAYER_GLOBAL.readPointer();
    if (p.isNull()) return null;
    return [p.add(PHYS_ORIGIN).readFloat(),
            p.add(PHYS_ORIGIN + 4).readFloat(),
            p.add(PHYS_ORIGIN + 8).readFloat()];
}

// Candidate CPhysicsPart pos.origin offsets (natural-alignment walk lands 104..112
// depending on whether the part has a vtable; verified per-call against the player).
const CANDS = [104, 108, 112, 100];
let posOff = -1;

Interceptor.attach(UPDATE, {
    onEnter(args) {
        this.type = args[0].toInt32();
        this.part = args[2];
    },
    onLeave(rv) {
        if (wantType >= 0 && this.type !== wantType) return;
        const po = playerOrigin();
        if (po === null) return;
        if (posOff < 0) {
            // Auto-verify: the freshly updated particle part must sit near the player
            // (the fire targets the player; anything else in flight is also <10m out).
            for (const c of CANDS) {
                try {
                    const x = this.part.add(c).readFloat();
                    const y = this.part.add(c + 4).readFloat();
                    const z = this.part.add(c + 8).readFloat();
                    const d2 = (x-po[0])*(x-po[0]) + (y-po[1])*(y-po[1]) + (z-po[2])*(z-po[2]);
                    if (isFinite(d2) && d2 < 100.0) { posOff = c; send({t:'off', off:c}); break; }
                } catch (e) {}
            }
            if (posOff < 0) return;
        }
        try {
            // Owning object id: particle parts belong to the emitter's own particle
            // PhysicsObj (makeParticleObject), whose id distinguishes emitters; log it
            // so one effect's stream can be isolated from ambient emitters of the same
            // type (torch smoke etc.). physobj @ +224 (live-verified), id @ +8.
            let owner = 0;
            try {
                const phys = this.part.add(224).readPointer();
                if (!phys.isNull()) owner = phys.add(8).readU32();
            } catch (e2) {}
            const x = this.part.add(posOff).readFloat();
            const y = this.part.add(posOff + 4).readFloat();
            const z = this.part.add(posOff + 8).readFloat();
            rows.push({ type: this.type, owner: owner >>> 0,
                        dx: +(x - po[0]).toFixed(3), dy: +(y - po[1]).toFixed(3), dz: +(z - po[2]).toFixed(3) });
        } catch (e) {}
    }
});

rpc.exports = {
    setType(t) { wantType = t; },
    drain() { const out = rows.slice(); rows.length = 0; return out; }
};
send({t:'ready'});
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--type", type=int, default=7, help="ParticleType filter (-1 = all)")
    ap.add_argument("--seconds", type=int, default=15)
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(JS)
    sc.on("message", lambda mo, d: print("  [js]", mo.get("payload"), file=sys.stderr)
          if mo.get("type") == "send" else print("  [js-err]", mo, file=sys.stderr))
    sc.load()
    sc.exports_sync.set_type(args.type)
    print(f"listening {args.seconds}s for Particle::Update (type={args.type}); "
          f"fire the effect now (py ac_playscript_fire.py 0x3300068F)", flush=True)
    t0 = time.time()
    seen = 0
    while time.time() - t0 < args.seconds:
        time.sleep(1.0)
        for r in sc.exports_sync.drain():
            print(f"  type={r['type']} owner=0x{r['owner']:08X} d=({r['dx']},{r['dy']},{r['dz']})", flush=True)
            seen += 1
    print(f"total: {seen} update sample(s) (deltas are vs the player origin, AC meters)")
    return 0 if seen else 2


if __name__ == "__main__":
    sys.exit(main())
