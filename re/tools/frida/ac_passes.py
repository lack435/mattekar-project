#!/usr/bin/env python3
"""Dump EVERY D3D9 EndScene pass for a short burst, with the discriminators we
might use to pick AC's main 3D scene pass: projection _22 (vertical FOV), the
viewport rect, whether render-target 0 IS the swapchain backbuffer (+ its size),
and the decoded camera world position (-t*R^T, Z-up).

AC emits several passes per displayed frame (main scene, sky/environment, the 3D
tooltip-preview model, UI/compass). This shows their structure so the bridge can
reliably gate to the real scene camera. Eject the bridge first so Frida's
Interceptor on EndScene doesn't collide with the MinHook inline hook.

Usage:  py re/tools/frida/ac_passes.py [--passes N]
        (hover an object to capture the tooltip-preview pass)
"""
import argparse
import os
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed")

# _load lives beside this file; make `py re/tools/frida/ac_passes.py` work from the repo
# root, where this directory is not otherwise on sys.path.
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _load  # noqa: E402

PROC = "acclient.exe"

JS = r"""
'use strict';
const PSZ = Process.pointerSize;
const V_RELEASE = 2, V_GETBACKBUFFER = 18, V_GETRENDERTARGET = 38;
const V_GETTRANSFORM = 45, V_GETVIEWPORT = 48;
const SURF_GETDESC = 12;
const D3DTS_VIEW = 2, D3DTS_PROJECTION = 3;
const MAX_PASSES = __MAXPASSES__;

function vfn(obj, idx, ret, args) {
  const fn = obj.readPointer().add(idx * PSZ).readPointer();
  return new NativeFunction(fn, ret, args, 'stdcall');
}

// NEVER hardcode a d3d9.dll RVA here -- resolve it at run time. That rule, the Decal
// guard that comes with it (ADR 0008 B0(a)), and the incident that taught us both now
// live in ONE place: _endscene.js, which the line below pulls in. It defines
// resolveEndScene(), getEndSceneAddr(), endSceneLooksSane() and endSceneRva().
//
// This probe used to carry its own resolver with a FALLBACK_ENDSCENE_RVA of 0x666d0.
// That address is now MID-function (Windows Update moved d3d9.dll), so the fallback is
// gone entirely: there is no guessed address to fall back to. The local copy also
// predated the Decal guard, so it created a throwaway device even when Decal was loaded
// -- which blanks Virindi's overlay. The shared resolver goes device-free under Decal.
//
// The Python side must run this source through _load.resolve_includes() (it does; see
// main() below). If it did not, the line would stay a comment, resolveEndScene would be
// undefined, and main()'s try/catch reports a `pump` failure -- no hook, no guessed
// address.
// #include _endscene.js

const mat = Memory.alloc(64);
function readMat(GetTransform, dev, state) {
  if (GetTransform(dev, state, mat) !== 0) return null;
  const m = []; for (let i = 0; i < 16; i++) m.push(mat.add(i*4).readFloat());
  return m;
}
function camPos(m) { // -t*R^T (Z-up), matches present_hook.cpp
  return [ -(m[12]*m[0]+m[13]*m[1]+m[14]*m[2]),
           -(m[12]*m[4]+m[13]*m[5]+m[14]*m[6]),
           -(m[12]*m[8]+m[13]*m[9]+m[14]*m[10]) ];
}

let n = 0;
let lastSig = '';
function main() {
  let endScene = null;
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
    endScene = resolveEndScene();
  } catch (e) {
    // No fallback RVA: every pass this probe would report from a guessed address is
    // fiction. Fail loudly and install nothing.
    send({ type:'pump', ok:false, error: String(e && e.message ? e.message : e) });
    return;
  }
  // Which branch the shared resolver took -- mirrors its own Decal test.
  const how = Process.findModuleByName('Inject.dll') !== null ? 'decal-saved' : 'throwaway-device';
  send({ type:'info', endScene: endScene.toString(), rva: endSceneRva(endScene), how });

  const vpbuf = Memory.alloc(24);
  const ppRT = Memory.alloc(PSZ), ppBB = Memory.alloc(PSZ), descbuf = Memory.alloc(40);

  Interceptor.attach(endScene, { onEnter(args) {
    if (n >= MAX_PASSES) return;
    const dev = args[0];
    try {
      const GetTransform = vfn(dev, V_GETTRANSFORM, 'int', ['pointer','uint','pointer']);
      const proj = readMat(GetTransform, dev, D3DTS_PROJECTION);
      const view = readMat(GetTransform, dev, D3DTS_VIEW);
      const GetViewport = vfn(dev, V_GETVIEWPORT, 'int', ['pointer','pointer']);
      let vp = null;
      if (GetViewport(dev, vpbuf) === 0) vp = [vpbuf.readU32(), vpbuf.add(4).readU32(), vpbuf.add(8).readU32(), vpbuf.add(12).readU32()];
      // RT0 == backbuffer?
      const GetRenderTarget = vfn(dev, V_GETRENDERTARGET, 'int', ['pointer','uint','pointer']);
      const GetBackBuffer = vfn(dev, V_GETBACKBUFFER, 'int', ['pointer','uint','uint','uint','pointer']);
      let rtIsBB = null, rtW = null, rtH = null;
      ppRT.writePointer(NULL); ppBB.writePointer(NULL);
      const grt = GetRenderTarget(dev, 0, ppRT);
      const gbb = GetBackBuffer(dev, 0, 0, 0, ppBB);
      const rt = (grt === 0) ? ppRT.readPointer() : NULL;
      const bb = (gbb === 0) ? ppBB.readPointer() : NULL;
      if (!rt.isNull() && !bb.isNull()) rtIsBB = rt.equals(bb);
      if (!rt.isNull()) {
        const GetDesc = vfn(rt, SURF_GETDESC, 'int', ['pointer','pointer']);
        if (GetDesc(rt, descbuf) === 0) { rtW = descbuf.add(24).readU32(); rtH = descbuf.add(28).readU32(); }
      }
      if (!rt.isNull()) vfn(rt, V_RELEASE, 'uint', ['pointer'])(rt);
      if (!bb.isNull()) vfn(bb, V_RELEASE, 'uint', ['pointer'])(bb);

      const proj22 = proj ? proj[5] : null;
      // D3D LH perspective near/far from proj._33 (proj[10]) and proj._43 (proj[14]):
      // near = -_43/_33, far = -_43/(_33-1). A model preview uses a much closer far.
      const nf = (proj && Math.abs(proj[10]) > 1e-6 && Math.abs(proj[10]-1) > 1e-6)
        ? [-proj[14]/proj[10], -proj[14]/(proj[10]-1)] : null;
      const pos = view ? camPos(view) : null;
      // Camera basis vectors' world Z-components: right.z=m[2], up.z=m[6], fwd.z=m[10].
      // AC's main scene is Z-up so the camera's up is ~world+Z (|up.z| large) and its
      // right is horizontal (right.z~0); the tooltip's Y-up frame inverts that.
      const axz = view ? [view[2], view[6], view[10]] : null;
      // Dedup consecutive identical passes so a stray (tooltip/transient) pass
      // stands out instead of being buried under thousands of identical scene passes.
      const sig = [proj22 ? proj22.toFixed(2) : 'x',
                   vp ? vp.join(',') : 'x', rtIsBB,
                   axz ? axz.map(v => (v*4).toFixed(0)).join(',') : 'x',
                   pos ? pos.map(v => Math.round(v)).join(',') : 'x'].join('|');
      if (sig === lastSig) return;
      lastSig = sig;
      send({ type:'pass', i:n++, proj22, vp, rtIsBB, rtW, rtH, pos, axz, nf });
    } catch (e) { send({ type:'error', msg:''+e }); }
  }});
}
try { main(); } catch (e) { send({ type:'fatal', msg:''+e }); }
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--passes", type=int, default=120)
    ap.add_argument("--seconds", type=float, default=8.0)
    args = ap.parse_args()

    session = ac_frida_target.attach(PROC)
    # resolve_includes AFTER the __MAXPASSES__ substitution: the included resolver is
    # not a template and must not be scanned for placeholders.
    src = _load.resolve_includes(JS.replace("__MAXPASSES__", str(args.passes)),
                                 _origin=__file__)
    script = session.create_script(src)

    rows = []

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr); return
        p = msg["payload"]
        t = p.get("type")
        if t == "info":
            print(f"EndScene={p['endScene']} (d3d9.dll+{p['rva']}, {p['how']})\n")
            print(f"{'#':>3} {'upZ':>6} | {'near':>6} {'far':>8} | camera pos (Z-up)")
        elif t == "pump":
            # Only sent on failure: EndScene did not resolve, so no hook was installed
            # and no passes will arrive. There is deliberately no fallback RVA.
            print(f"EndScene did NOT resolve: {p.get('error')}\n"
                  f"  no hook installed -- refusing to attach to a guessed address.",
                  file=sys.stderr)
        elif t == "pass":
            rows.append(p)
            pos = p.get("pos") or [0, 0, 0]
            ax = p.get("axz") or [0, 0, 0]
            nf = p.get("nf") or [0, 0]
            print(f"{p['i']:>3} {ax[1]:>6.2f} | {nf[0]:>6.2f} {nf[1]:>8.1f} | "
                  f"({pos[0]:>8.2f},{pos[1]:>8.2f},{pos[2]:>8.2f})")
        elif t in ("error", "fatal"):
            print(f"[{t}] {p['msg']}", file=sys.stderr)

    script.on("message", on_message)
    script.load()
    print(f"capturing up to {args.passes} passes ({args.seconds:.0f}s window)...\n")
    time.sleep(args.seconds)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    print(f"\ndone ({len(rows)} passes).")


if __name__ == "__main__":
    sys.exit(main())
