r"""Lighting test driver: WRITE desired lighting states into the live client so the
whole mirror pipeline (client globals -> bridge GatherLighting -> shared memory ->
UE UpdateAcSun) can be exercised without waiting for the real day cycle.

Writes the inline LightParms global (Render::world_lights, RVA 0x4682B0 --
layout live-verified, see re/offsets/globals.md "World lighting globals"). The
client only rewrites this struct on day-group boundaries (verified: constant
over a 16-minute watch), so writes stick; we also re-apply every tick to be
safe. The original values are snapshotted on attach and restored on exit
(Ctrl+C safe). Timer::cur_time is deliberately NOT touched -- the master clock
drives physics/animation/idle-logout and warping it has blast radius.

Writes are NOT atomic vs the client's render thread: a frame can read a torn
color/direction mid-write. Acceptable for a debug tool (a one-frame glitch
during a sweep is invisible; the state is re-applied every 100 ms). Likewise
if the client dies mid-drive the finally-restore can throw and leave the last
synthetic state -- self-healing: the client rewrites LightParms from its own
day/night sim at the next day-group boundary.

DEPRECATED: the long-term replacement exists -- the in-UE developer menu
(console command `ac.LightingMenu`, ue/.../AcLightingMenu.cpp) writes
AcDebugControl in bridge shared memory (protocol v13) and the bridge applies
it in-process (bridge/src/lighting_apply.cpp) -- no Frida. Same write target
either way. This script is kept as a fallback for when the bridge/UE are not
running.

Usage:
  py re/tools/frida/ac_lighting_drive.py set --sun-dir 0.7,0,0.7 \
        [--sun-color 1,0.5,0.2] [--ambient 0.2,0.2,0.3] [--hold N]
      Write one state (re-applied for N seconds, default 30), then restore.

  py re/tools/frida/ac_lighting_drive.py cycle [seconds]
      Sweep a full day arc (dawn -> noon -> dusk -> night -> dawn) over the
      given duration (default 120 s), then restore. Night keeps the sun valid
      but dim/cool from the mirrored azimuth (moonlight stand-in), so the UE
      rig's dark-end behavior is exercised too.
"""
import argparse
import math
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

SCRIPT = r"""
const BASE = ptr('0x400000');
const LP = BASE.add(0x4682B0);   // inline LightParms (re/offsets/globals.md)
// +0 ambient rgb (3f), +12 sunlight rgb (3f), +24 sun dir (3f), +36 valid dword

function readState() {
    const f = [];
    for (let i = 0; i < 9; i++) f.push(LP.add(i * 4).readFloat());
    return { floats: f, valid: LP.add(36).readU32() };
}

rpc.exports = {
    snapshot() { return readState(); },
    apply(amb, sun, dir, valid) {
        const f = amb.concat(sun, dir);
        for (let i = 0; i < 9; i++) LP.add(i * 4).writeFloat(f[i]);
        LP.add(36).writeU32(valid ? 1 : 0);
        return true;
    },
    restore(state) {
        for (let i = 0; i < 9; i++) LP.add(i * 4).writeFloat(state.floats[i]);
        LP.add(36).writeU32(state.valid >>> 0);
        return true;
    }
};
"""


def vec(s):
    parts = [float(x) for x in s.split(",")]
    if len(parts) != 3:
        raise argparse.ArgumentTypeError("expected x,y,z")
    return parts


def day_state(frac):
    """Synthetic day arc. frac in [0,1): 0 = dawn, 0.25 = noon, 0.5 = dusk,
    0.75 = midnight. Returns (ambient, sun_color, sun_dir) matching the client's
    conventions: dir points TOWARD the sun, its length is the intensity factor."""
    theta = frac * 2.0 * math.pi          # dawn = sun on +x horizon
    elev = math.sin(theta)                # >0 day, <0 night
    azim = math.cos(theta)
    if elev >= 0.0:                       # daytime: warm sun, arc east -> west
        warm = min(1.0, 0.3 + elev)       # whiter at noon, redder at the horizons
        sun = [1.0, 0.6 + 0.35 * warm, 0.3 + 0.4 * warm]
        scale = 0.15 + 0.5 * elev         # ~0.65 at noon, like the live 0.635
        d = [azim * (1.0 - elev * 0.6), 0.15, max(elev, 0.03)]
        amb_l = 0.15 + 0.25 * elev
        amb = [0.9 * amb_l, 0.9 * amb_l, amb_l]
    else:                                 # night: dim cool "moon" from mirrored azimuth
        sun = [0.4, 0.45, 0.7]
        scale = 0.06
        d = [-azim * 0.7, 0.15, max(-elev, 0.05)]
        amb = [0.02, 0.02, 0.04]
    n = max(math.sqrt(sum(v * v for v in d)), 1e-6)  # NaN insurance if the arc is edited
    d = [v / n * scale for v in d]
    return amb, sun, d


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="mode", required=True)
    p_set = sub.add_parser("set")
    p_set.add_argument("--sun-dir", type=vec, required=True,
                       help="to-sun vector x,y,z (length = intensity factor)")
    p_set.add_argument("--sun-color", type=vec, default=[1.0, 0.945, 0.706])
    p_set.add_argument("--ambient", type=vec, default=[0.355, 0.355, 0.393])
    p_set.add_argument("--hold", type=float, default=30.0, help="seconds to hold, then restore")
    p_cyc = sub.add_parser("cycle")
    p_cyc.add_argument("seconds", type=float, nargs="?", default=120.0)
    args = ap.parse_args()

    session = ac_frida_target.attach()
    script = session.create_script(SCRIPT)
    script.load()
    rpc = script.exports_sync
    saved = rpc.snapshot()
    print(f"snapshot: floats={['%.3f' % f for f in saved['floats']]} valid={saved['valid']}")
    try:
        if args.mode == "set":
            if sum(v * v for v in args.sun_dir) < 1e-9:
                sys.exit("set: --sun-dir must be non-zero (its length is the intensity factor)")
            end = time.time() + args.hold
            while time.time() < end:
                rpc.apply(args.ambient, args.sun_color, args.sun_dir, 1)
                time.sleep(0.1)
        else:
            t0 = time.time()
            while (t := time.time() - t0) < args.seconds:
                amb, sun, d = day_state((t / args.seconds) % 1.0)
                rpc.apply(amb, sun, d, 1)
                frac = t / args.seconds
                sys.stdout.write(f"\rday {frac:5.1%}  dir=({d[0]:+.2f},{d[1]:+.2f},{d[2]:+.2f}) "
                                 f"sun=({sun[0]:.2f},{sun[1]:.2f},{sun[2]:.2f})   ")
                sys.stdout.flush()
                time.sleep(0.1)
            print()
    finally:
        rpc.restore(saved)
        print("restored original lighting")
        session.detach()


if __name__ == "__main__":
    main()
