// P3 spike: how SmartBox.m_fGameFOV reaches the retail scene projection.
//
// SmartBox::RenderNormalMode 0x453B40 calls Render::SetFOVRad(m_fGameFOV /
// (RenderDevice.m_ViewportAspectRatio - 0.1)) every frame; this probe reads the scene pass's
// D3D PROJECTION at EndScene, keyed by viewport and fovY (the scene pass is the full-window
// one), with the client's FOV, then with m_fGameFOV set to TEST_FOV, and puts the client's value
// back. Read-only apart from that one float, which is written and restored from EndScene (the
// render thread); the frame in which a write lands is not counted, since its projection was
// set before the write.
'use strict';
// #include _endscene.js

const TEST_FOV = 1.0;
const PHASE_S = 2;

const base = Process.getModuleByName('acclient.exe').base;
const A = (va) => base.add(va - 0x400000);
const SB = A(0x83DA58).readPointer();
const RENDER = A(0x870340).readPointer();
const V_GETTRANSFORM = 45;
const V_GETVIEWPORT = 48;
const mat = Memory.alloc(64);
const vp = Memory.alloc(24);
const vfn = (obj, i, ret, args) => new NativeFunction(obj.readPointer().add(i * 4).readPointer(), ret, args, 'stdcall');

const clientFov = SB.add(0xC0).readFloat();
const aspect = RENDER.add(0xA8).readFloat();
let phase = 'client';
let request = null;  // 'test' or 'restore', set by a timer, applied at the next EndScene
const seen = {client: {}, test: {}};
let listener = null;
listener = Interceptor.attach(resolveEndScene(), {
  onEnter(args) {
    if (request === 'test') {
      SB.add(0xC0).writeFloat(TEST_FOV);
      request = null;
      phase = 'switching';
      return;
    }
    if (request === 'restore') {
      SB.add(0xC0).writeFloat(clientFov);
      request = 'done';
      listener.detach();
      const predicted = (fov) => (fov / (aspect - 0.1) * 180 / Math.PI).toFixed(3);
      send({clientFov, aspect, predicted_fovY: {client: predicted(clientFov), test: predicted(TEST_FOV)}, seen});
      return;
    }
    if (phase === 'switching') { phase = 'test'; return; }
    if (request === 'done') return;
    const dev = args[0];
    if (vfn(dev, V_GETVIEWPORT, 'int', ['pointer', 'pointer'])(dev, vp) !== 0) return;
    if (vfn(dev, V_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, 3, mat) !== 0) return;
    const m11 = mat.readFloat(), m22 = mat.add(20).readFloat();
    const fovY = 2 * Math.atan(1 / m22) * 180 / Math.PI;
    const key = `${vp.add(8).readU32()}x${vp.add(12).readU32()} fovY=${fovY.toFixed(3)} aspect=${(m22 / m11).toFixed(4)}`;
    seen[phase][key] = (seen[phase][key] || 0) + 1;
  }
});

setTimeout(() => { request = 'test'; }, PHASE_S * 1000);
setTimeout(() => { request = 'restore'; }, 2 * PHASE_S * 1000);
