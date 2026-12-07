r"""Live probe: capture ObjDesc application (part swaps / subpalettes / texture swaps).

Answers the RE questions for character customization + equipped armor (the mirror
renders every character as the naked default body because it ignores ObjDesc):

  - What does the client's in-memory ObjDesc look like (list layout, field offsets)?
  - Which (object, part, palette/texture/gfxobj) tuples are applied to clothed NPCs?

Hooks (VAs from re/chorizite, no-ASLR base 0x400000):
  ObjDesc::AddSubpalette        0x5ACA20  builder: structured subpalette args
  ObjDesc::AddTextureMapChange  0x5ACAC0  builder: structured texmap args
  ObjDesc::AddAnimPartChange    0x5ACB30  builder: structured part-swap args
  CPhysicsObj::DoObjDescChanges 0x510500  apply: (physobj -> objdesc) + raw dump

Builder hooks record per-ObjDesc-pointer accumulations; the apply hook correlates
them to the physics object and hexdumps the ObjDesc so the struct layout can be
decoded against the ground-truth args. ATTACH BEFORE WORLD ENTRY (objects created
pre-attach never re-fire; same capture-timing hole as the SetTextureMap hook).

Usage:  py re/tools/frida/ac_objdesc_probe.py [--timeout 90]
Writes newline-delimited JSON events to re/tools/frida/objdesc_capture.jsonl.
"""
import argparse
import json
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "objdesc_capture.jsonl")

SCRIPT = r"""
const BASE = ptr('0x400000');
const va = (a) => BASE.add(a - 0x400000);

function send_ev(ev) { send(ev); }

// Builder hooks: thiscall => ecx = ObjDesc*, args on stack.
function hookBuilder(name, addr, argc) {
    Interceptor.attach(va(addr), {
        onEnter(args) {
            const a = [];
            // thiscall via frida x86: this in ecx
            const objdesc = this.context.ecx;
            for (let i = 0; i < argc; i++) {
                a.push(this.context.esp.add(4 + i * 4).readU32());
            }
            send_ev({ ev: name, objdesc: objdesc.toString(), args: a.map(x => '0x' + x.toString(16)) });
        }
    });
}

// AddSubpalette(SubpaletteArgs?) / AddTextureMapChange / AddAnimPartChange:
// arg counts unknown -- capture 4 stack dwords each and decode offline.
hookBuilder('subpal', 0x5ACA20, 4);
hookBuilder('texmap', 0x5ACAC0, 4);
hookBuilder('animpart', 0x5ACB30, 4);

// CPhysicsObj::DoObjDescChanges(ObjDesc*): ecx = CPhysicsObj, [esp+4] = ObjDesc*.
Interceptor.attach(va(0x510500), {
    onEnter(args) {
        const phys = this.context.ecx;
        const desc = this.context.esp.add(4).readPointer();
        let id = 0;
        try { id = phys.add(8).readU32(); } catch (e) {}
        let dump = '';
        try { dump = hexdump(desc, { length: 0x60, header: false, ansi: false }); } catch (e) {}
        send_ev({ ev: 'apply', phys: phys.toString(), id: '0x' + id.toString(16),
                  objdesc: desc.toString(), dump: dump });
    }
});

// ClothingTable::BuildObjDesc(const): log so armor-driven builds are attributable.
Interceptor.attach(va(0x5A89B0), {
    onEnter(args) {
        send_ev({ ev: 'clothing_build', clothing_table: this.context.ecx.toString() });
    }
});

send_ev({ ev: 'ready' });
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--timeout", type=float, default=90.0, help="capture window seconds after attach")
    opts = ap.parse_args()

    session = None
    deadline = time.time() + 60
    while session is None:
        try:
            session = ac_frida_target.attach()
        except frida.ProcessNotFoundError:
            if time.time() > deadline:
                sys.exit("acclient.exe not found within 60s -- launch it (ac_login.py) first")
            time.sleep(0.5)

    events = []

    def on_message(msg, _data):
        if msg.get("type") == "send":
            events.append(msg["payload"])
        else:
            print(msg, flush=True)

    script = session.create_script(SCRIPT)
    script.on("message", on_message)
    script.load()
    print(f"attached; capturing for {opts.timeout:.0f}s -> {OUT}", flush=True)

    end = time.time() + opts.timeout
    while time.time() < end:
        time.sleep(1)

    with open(OUT, "w") as f:
        for ev in events:
            f.write(json.dumps(ev) + "\n")
    counts = {}
    for ev in events:
        counts[ev.get("ev")] = counts.get(ev.get("ev"), 0) + 1
    print(f"captured {len(events)} events: {counts}", flush=True)
    session.detach()


if __name__ == "__main__":
    main()
