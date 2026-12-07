r"""Live READ probe for the world lighting globals (lighting overhaul phase 3a).

Verifies, against the running client, everything the bridge's GatherLighting()
will hard-code (see re/chorizite/render.md + re/offsets/globals.md):

  1. Render::world_lights @ RVA 0x4682B0 -- pointer or inline LightParms? And the
     LightParms layout: ambient_color / sunlight_color (RGBColor: 3 floats vs
     packed dword?), sunlight direction (Vector3), m_bSunlightValid (byte).
  2. Timer::cur_time @ RVA 0x4379a8 -- double, direct value; confirm it advances.
  3. SmartBox @ RVA 0x43DA58 -- locate game_ambient_level (float) /
     game_ambient_color (uint32) by scanning the struct region.

Modes:
  py re/tools/frida/ac_lighting_probe.py            one snapshot (layout dump)
  py re/tools/frida/ac_lighting_probe.py watch [s]  sample every 2s for s seconds
                                                    (default 120) -- run across an
                                                    in-game dawn/dusk to see the sun
                                                    vector/colors animate

Results append to lighting_capture.jsonl next to this script.
"""
import json
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lighting_capture.jsonl")

SCRIPT = r"""
const BASE = ptr('0x400000');
const WORLD_LIGHTS = BASE.add(0x4682B0);   // Render::world_lights (LightParms* or inline?)
const CUR_TIME     = BASE.add(0x4379a8);   // Timer::cur_time (double, direct value)
const SMARTBOX     = BASE.add(0x43DA58);   // SmartBox* (singleton; camera reads validate this)

function f32(p, off) { try { return p.add(off).readFloat(); } catch (e) { return null; } }
function u32(p, off) { try { return p.add(off).readU32(); } catch (e) { return null; } }
function hexAt(p, len) { try { return hexdump(p, { length: len, header: false, ansi: false }); } catch (e) { return 'read-fail'; } }
function plausibleColorF(v) { return v !== null && v >= 0.0 && v <= 4.0; }

// Decode a candidate LightParms at p under the "RGBColor = 3 floats" hypothesis:
//   +0  ambient rgb (3f)   +12 sunlight rgb (3f)   +24 sunlight dir (3f)   +36 valid byte
function decodeFloats(p) {
    const amb = [f32(p, 0), f32(p, 4), f32(p, 8)];
    const sun = [f32(p, 12), f32(p, 16), f32(p, 20)];
    const dir = [f32(p, 24), f32(p, 28), f32(p, 32)];
    let valid = null;
    try { valid = p.add(36).readU8(); } catch (e) {}
    const len = dir.every(v => v !== null) ?
        Math.sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]) : null;
    return {
        ambient_rgb: amb, sunlight_rgb: sun, sun_dir: dir, dir_len: len, valid_byte: valid,
        looks_right: amb.every(plausibleColorF) && sun.every(plausibleColorF) &&
                     len !== null && len > 0.5 && len < 1.5,
    };
}

// Alternative hypothesis: RGBColor packed dwords at +0/+4, dir at +8..+16, valid +20.
function decodePacked(p) {
    return {
        ambient_argb: '0x' + (u32(p, 0) >>> 0).toString(16),
        sunlight_argb: '0x' + (u32(p, 4) >>> 0).toString(16),
        sun_dir: [f32(p, 8), f32(p, 12), f32(p, 16)],
        valid_byte: (() => { try { return p.add(20).readU8(); } catch (e) { return null; } })(),
    };
}

rpc.exports = {
    snapshot(withDumps) {
        const out = { t_wall: Date.now() / 1000 };
        out.cur_time = CUR_TIME.readDouble();

        // world_lights: try pointer-deref first; a heap/module pointer reads cleanly and
        // points at data whose float decode passes the plausibility check.
        const asPtr = WORLD_LIGHTS.readPointer();
        out.global_dword = asPtr.toString();
        // Pointer hypothesis needs a 4-aligned, readable, heap-range value; an unaligned
        // dword here is data (e.g. a float), not a pointer.
        let target = null, kind = null;
        if (!asPtr.isNull() && asPtr.compare(ptr('0x10000')) > 0 &&
            (asPtr.toUInt32() & 3) === 0) {
            try { asPtr.readU32(); target = asPtr; kind = 'pointer'; } catch (e) {}
        }
        if (target === null) { target = WORLD_LIGHTS; kind = 'inline'; }
        out.kind = kind;
        out.decode_floats = decodeFloats(target);
        out.decode_packed = decodePacked(target);
        if (withDumps) out.hex = hexAt(target, 0x80);
        // Always also decode INLINE at the global itself (both hypotheses side by side).
        out.inline_decode_floats = decodeFloats(WORLD_LIGHTS);
        if (withDumps) out.inline_hex = hexAt(WORLD_LIGHTS, 0x80);

        // SmartBox ambient: dump a region and scan for (float in 0..1 adjacent to an
        // ARGB-looking dword) pairs -- game_ambient_level / game_ambient_color.
        const sb = SMARTBOX.readPointer();
        out.smartbox = sb.toString();
        if (!sb.isNull()) {
            const hits = [];
            for (let off = 0; off < 0x200; off += 4) {
                const fv = f32(sb, off);
                const dv = u32(sb, off + 4);
                if (fv !== null && dv !== null && fv >= 0.0 && fv <= 1.0 &&
                    (dv >>> 24) === 0xFF && fv !== 0.0) {
                    hits.push({ off: off, level: fv, color: '0x' + (dv >>> 0).toString(16) });
                }
            }
            out.smartbox_ambient_candidates = hits;
            if (withDumps) out.smartbox_hex = hexAt(sb, 0x200);
        }
        return out;
    }
};
"""


def main():
    watch = len(sys.argv) > 1 and sys.argv[1] == "watch"
    dur = int(sys.argv[2]) if len(sys.argv) > 2 else 120
    session = ac_frida_target.attach()
    script = session.create_script(SCRIPT)
    script.on("message", lambda m, d: print("MSG", m) if m.get("type") != "send" else None)
    script.load()
    with open(OUT, "a") as f:
        if watch:
            end = time.time() + dur
            while time.time() < end:
                r = script.exports_sync.snapshot(False)
                d = r.get("decode_floats", {})
                print(f"t={r['cur_time']:.1f} dir={d.get('sun_dir')} "
                      f"sun={d.get('sunlight_rgb')} amb={d.get('ambient_rgb')} "
                      f"valid={d.get('valid_byte')}", flush=True)
                f.write(json.dumps(r) + "\n")
                time.sleep(2)
        else:
            r = script.exports_sync.snapshot(True)
            print(json.dumps(r, indent=2), flush=True)
            f.write(json.dumps(r) + "\n")
    print(f"-> {OUT}", flush=True)
    session.detach()


if __name__ == "__main__":
    main()
