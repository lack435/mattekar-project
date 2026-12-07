// Capture one acclient backbuffer frame through the live D3D9 device.
//
// This is the client-side half of the ac-bridge capture_client_frame MCP tool.
// It deliberately captures in-process at EndScene rather than targeting the AC
// window: achost normally hides that window, and desktop/window capture can
// return black or grab the wrong application. The D3D calls are the same proven
// path used by portalspace_capture.js.
'use strict';

const PSZ = Process.pointerSize;
const DEV_GETBACKBUFFER = 18;
const DEV_GETRTDATA = 32;
const DEV_CREATEOFFSCREEN = 36;
const S_RELEASE = 2;
const S_GETDESC = 12;
const S_LOCKRECT = 13;
const S_UNLOCKRECT = 14;
const D3DPOOL_SYSTEMMEM = 2;
const D3DLOCK_READONLY = 0x10;

function vslot(obj, index) {
  return obj.readPointer().add(index * PSZ).readPointer();
}

function vfn(obj, index, ret, args) {
  return new NativeFunction(vslot(obj, index), ret, args, 'stdcall');
}

function release(surface) {
  if (!surface.isNull()) {
    vfn(surface, S_RELEASE, 'uint', ['pointer'])(surface);
  }
}

function captureBackbuffer(device) {
  const ppBackbuffer = Memory.alloc(PSZ);
  let hr = vfn(device, DEV_GETBACKBUFFER, 'int',
    ['pointer', 'uint', 'uint', 'uint', 'pointer'])(device, 0, 0, 0, ppBackbuffer);
  if (hr !== 0) throw new Error('GetBackBuffer failed: ' + hr);
  const backbuffer = ppBackbuffer.readPointer();

  let systemSurface = ptr(0);
  try {
    const desc = Memory.alloc(32);
    hr = vfn(backbuffer, S_GETDESC, 'int', ['pointer', 'pointer'])(backbuffer, desc);
    if (hr !== 0) throw new Error('GetDesc failed: ' + hr);
    const format = desc.readU32();
    const width = desc.add(24).readU32();
    const height = desc.add(28).readU32();

    const ppSystem = Memory.alloc(PSZ);
    hr = vfn(device, DEV_CREATEOFFSCREEN, 'int',
      ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(
        device, width, height, format, D3DPOOL_SYSTEMMEM, ppSystem, ptr(0));
    if (hr !== 0) throw new Error('CreateOffscreenPlainSurface failed: ' + hr);
    systemSurface = ppSystem.readPointer();

    hr = vfn(device, DEV_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(
      device, backbuffer, systemSurface);
    if (hr !== 0) throw new Error('GetRenderTargetData failed: ' + hr);

    const locked = Memory.alloc(8);
    hr = vfn(systemSurface, S_LOCKRECT, 'int',
      ['pointer', 'pointer', 'pointer', 'uint'])(
        systemSurface, locked, ptr(0), D3DLOCK_READONLY);
    if (hr !== 0) throw new Error('LockRect failed: ' + hr);
    try {
      const pitch = locked.readInt();
      const bits = locked.add(4).readPointer();
      send({type: 'frame', width, height, pitch, format},
        bits.readByteArray(pitch * height));
    } finally {
      vfn(systemSurface, S_UNLOCKRECT, 'int', ['pointer'])(systemSurface);
    }
  } finally {
    release(systemSurface);
    release(backbuffer);
  }
}

// EndScene resolution is shared with every live probe. Never hardcode a d3d9
// RVA: system DLL updates move it, and a stale replaceFast target killed the
// client in the incident documented by re/offsets/camera.md.
// #include _endscene.js

let pending = false;
let completed = false;
let pumpError = 'EndScene not resolved';
let endSceneAddress = null;
let endSceneListener = null;

try {
  endSceneAddress = resolveEndScene();
  // Compose with the bridge's MinHook and any plugin chain. replaceFast would
  // temporarily replace that chain and require us to call a Frida trampoline
  // manually; unloading such a replacement while another EndScene invocation
  // is in flight can strand execution in freed script code. An entry listener
  // performs the readback before EndScene and then resumes the existing chain.
  endSceneListener = Interceptor.attach(endSceneAddress, {
    onEnter(args) {
      if (!pending || completed) return;
      pending = false;
      completed = true;
      try {
        captureBackbuffer(args[0]);
      } catch (e) {
        send({type: 'capture_error', error: String(e)});
      }
    }
  });
  pumpError = null;
  // Auto-arm so the generic run_frida_probe tool can smoke-test the D3D read
  // path even before an MCP server reload advertises capture_client_frame.
  pending = true;
  send({type: 'pump', ok: true, endScene: endSceneAddress.toString(),
    rva: endSceneRva(endSceneAddress)});
} catch (e) {
  pumpError = String(e && e.message ? e.message : e);
  send({type: 'pump', ok: false, error: pumpError});
}

rpc.exports = {
  capture() {
    if (pumpError !== null) return {ok: false, error: pumpError};
    if (completed) return {ok: true, alreadyCompleted: true,
      endScene: endSceneAddress.toString(), rva: endSceneRva(endSceneAddress)};
    if (pending) return {ok: true, alreadyPending: true,
      endScene: endSceneAddress.toString(), rva: endSceneRva(endSceneAddress)};
    pending = true;
    return {ok: true, endScene: endSceneAddress.toString(),
      rva: endSceneRva(endSceneAddress)};
  }
};
