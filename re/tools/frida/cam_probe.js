// cam_probe.js -- read the LIVE camera from the D3D9 device at EndScene.
//
// Goal: determine how AC frames the scene so the bridge can publish AcCamera
// (origin/rotation/fov) instead of UE deriving a follow camera. Rather than RE
// the (still-unlocated) CameraManager singleton, we read the final view +
// projection straight off the device the client renders with.
//
// Method mirrors bridge/src/present_hook.cpp: resolve the shared d3d9!EndScene code
// address at run time, Interceptor.attach it, and on a throttle call the device
// (args[0]) back for GetTransform(VIEW/PROJ), GetVertexShader (is the fixed-function
// pipe even in use?), and the first vertex-shader constant registers (where a
// view-proj would live if it's shader-based).
//
// Usage: py re/tools/frida/ac_camera.py   (client must be in-world)
'use strict';

const PSZ = Process.pointerSize; // 4 (32-bit client)

// IDirect3DDevice9 vtable indices (d3d9.h order).
const V_RELEASE     = 2;
const V_GETTRANSFORM = 45;
const V_GETVIEWPORT = 48;
const V_GETVSHADER  = 93;
const V_GETVSCONST  = 95;

// D3DTRANSFORMSTATETYPE
const D3DTS_VIEW = 2, D3DTS_PROJECTION = 3, D3DTS_WORLD = 256;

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
// If a loader does not substitute this marker, the line stays a comment, resolveEndScene
// is undefined, and main()'s try/catch below reports a `pump` failure -- no hook
// installed, client alive. Never "fix" that by attaching to a guessed address.
// #include _endscene.js

const mat = Memory.alloc(64);          // one D3DMATRIX (16 floats)
const ppShader = Memory.alloc(PSZ);
const consts = Memory.alloc(16 * 16);  // up to 16 vec4 constant registers

function readMat(GetTransform, dev, state) {
  if (GetTransform(dev, state, mat) !== 0) return null;
  const m = [];
  for (let i = 0; i < 16; i++) m.push(mat.add(i * 4).readFloat());
  return m;
}

let lastDump = 0;

function main() {
  let endScene = null;
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
    endScene = resolveEndScene();
  } catch (e) {
    // No fallback RVA: attaching to a guessed address would report garbage from the
    // middle of some other d3d9 function. Fail loudly and install nothing.
    send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
    return;
  }
  // Which branch the shared resolver took -- mirrors its own Decal test.
  const how = Process.findModuleByName('Inject.dll') !== null ? 'decal-saved' : 'throwaway-device';
  send({ type: 'info', endScene: endScene.toString(), rva: endSceneRva(endScene), how });

  Interceptor.attach(endScene, {
    onEnter(args) {
      const now = Date.now();
      if (now - lastDump < 40) return;   // tight, to catch per-pass VIEW alternation
      lastDump = now;
      const dev = args[0];
      try {
        const GetTransform = vfn(dev, V_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer']);
        const GetVShader = vfn(dev, V_GETVSHADER, 'int', ['pointer', 'pointer']);
        const GetVSConst = vfn(dev, V_GETVSCONST, 'int', ['pointer', 'uint', 'pointer', 'uint']);

        let shader = null;
        if (GetVShader(dev, ppShader) === 0) {
          const s = ppShader.readPointer();
          if (!s.isNull()) { shader = s.toString(); vfn(s, V_RELEASE, 'uint', ['pointer'])(s); }
        }

        const view = readMat(GetTransform, dev, D3DTS_VIEW);
        const proj = readMat(GetTransform, dev, D3DTS_PROJECTION);
        const world = readMat(GetTransform, dev, D3DTS_WORLD);

        // Viewport (X,Y,Width,Height) -- distinguishes the full scene pass from a
        // small compass/UI pass when AC emits several VIEW matrices per frame.
        const GetViewport = vfn(dev, V_GETVIEWPORT, 'int', ['pointer', 'pointer']);
        let vp = null;
        const vpbuf = Memory.alloc(24);
        if (GetViewport(dev, vpbuf) === 0) {
          vp = [vpbuf.readU32(), vpbuf.add(4).readU32(), vpbuf.add(8).readU32(), vpbuf.add(12).readU32()];
        }

        let vsc = null;
        if (GetVSConst(dev, 0, consts, 8) === 0) {
          vsc = [];
          for (let i = 0; i < 32; i++) vsc.push(consts.add(i * 4).readFloat());
        }
        send({ type: 'frame', dev: dev.toString(), shader, view, proj, world, vsc, vp });
      } catch (e) {
        send({ type: 'error', msg: '' + e });
      }
    }
  });
}

try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
