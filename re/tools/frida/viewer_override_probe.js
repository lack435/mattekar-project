// P3 spike (docs/marketing-capture-plan.md piece 4): can an outside pose drive the retail
// camera, and does the client let go of it cleanly?
//
// The per-frame camera path (re/offsets/camera.md "Viewer pose override"):
//   CPhysics::UseTime -> SmartBox::PlayerPhysicsUpdatedCallback:
//       viewer_sought_position = CameraManager::UpdateCamera(viewer)   (smoothed target)
//   SmartBox::update_viewer 0x453D80: sphere-sweep pivot -> sought, then
//   SmartBox::set_viewer 0x452C80 (__thiscall, Position* pos, int also_sought):
//       viewer = *pos; sound listener, sky position, SceneTool camera follow it.
// The probe swaps set_viewer's Position* for one it owns while HOLD_S runs, then stops
// swapping and samples the viewer as the client's own camera takes back over. Only the
// per-frame calls are swapped (also_sought == 0, from update_viewer); teleports, position
// blips and the no-cell / failed-sweep resets pass also_sought = 1 and go through untouched.
// Writes happen in set_viewer's entry listener, on the client's own thread.
//
// Test pose: the viewer at load, moved MOVE_M (world metres) and yawed YAW_DEG about world Z,
// with m_fGameFOV set to FOV_RAD (null keeps the client's). Read-only outside that window.
'use strict';

const HOLD_S = 10;
const MOVE_M = [-30.0, 0.0, 8.0];  // world x, y, z offset from the viewer at load
const YAW_DEG = 0.0;
const FOV_RAD = null;
const CELL = 'computed';  // 'computed' from the moved origin, or 'stale' (keep the start cell)

const base = Process.getModuleByName('acclient.exe').base;
const A = (va) => base.add(va - 0x400000);
const SET_VIEWER = A(0x452C80);
const SB = A(0x83DA58).readPointer();
const POSITION_VTABLE = A(0x797910);

// Prologue check: a moved or wrong address must hook nothing.
const expected = [0x83, 0xEC, 0x0C, 0x53, 0x8B, 0x5C, 0x24, 0x14];
const actual = Array.from(new Uint8Array(SET_VIEWER.readByteArray(8)));
if (actual.join() !== expected.join()) {
  send({error: 'set_viewer prologue mismatch', actual});
  throw new Error('prologue mismatch');
}

function readPos(p) {
  return {cell: p.add(4).readU32(),
          q: [0, 1, 2, 3].map(i => p.add(8 + 4 * i).readFloat()),
          o: [0, 1, 2].map(i => p.add(60 + 4 * i).readFloat())};
}

function quatMul(a, b) {  // (w,x,y,z)
  return [a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
          a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
          a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
          a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]];
}

// Frame_cache 0x535B30, verbatim: the 3x3 local-to-global matrix the frame carries.
function frameMatrix(q) {
  const [w, x, y, z] = q;
  const x2 = x + x, y2 = y + y, z2 = z + z;
  const wx = w * x2, wy = w * y2, wz = w * z2, xy = x * y2, xz = x * z2, yy = y * y2, yz = y * z2, zz = z * z2;
  const xx = 1.0 - x * x2;
  return [1.0 - yy - zz, xy + wz, xz - wy, xy - wz, xx - zz, yz + wx, xz + wy, yz - wx, xx - yy];
}

function writePos(p, pose) {
  p.writePointer(POSITION_VTABLE);
  p.add(4).writeU32(pose.cell);
  pose.q.forEach((v, i) => p.add(8 + 4 * i).writeFloat(v));
  frameMatrix(pose.q).forEach((v, i) => p.add(24 + 4 * i).writeFloat(v));
  pose.o.forEach((v, i) => p.add(60 + 4 * i).writeFloat(v));
}

// Outdoors a cell id is landblock x/y in the top bytes and a 1-based 24 m landcell index
// (column-major, 8 per side) below; an origin is local to its 192 m landblock.
function outdoorPose(cell, globalX, globalY, z, q) {
  const bx = Math.floor(globalX / 192), by = Math.floor(globalY / 192);
  const lx = globalX - bx * 192, ly = globalY - by * 192;
  const index = Math.floor(lx / 24) * 8 + Math.floor(ly / 24) + 1;
  return {cell: ((bx << 24) | (by << 16) | index) >>> 0, q, o: [lx, ly, z]};
}

const start = readPos(SB.add(8));
const half = YAW_DEG * Math.PI / 360;
const q = quatMul([Math.cos(half), 0, 0, Math.sin(half)], start.q);
const gx = (start.cell >>> 24) * 192 + start.o[0] + MOVE_M[0];
const gy = ((start.cell >>> 16) & 0xFF) * 192 + start.o[1] + MOVE_M[1];
const target = CELL === 'computed'
  ? outdoorPose(start.cell, gx, gy, start.o[2] + MOVE_M[2], q)
  : {cell: start.cell, q, o: [start.o[0] + MOVE_M[0], start.o[1] + MOVE_M[1], start.o[2] + MOVE_M[2]]};
const pose = Memory.alloc(72);
writePos(pose, target);
const fovSaved = SB.add(0xC0).readFloat();

let holding = true;
let fovRestored = FOV_RAD === null;
let swapped = 0;
const t0 = Date.now();
const listener = Interceptor.attach(SET_VIEWER, {
  onEnter(args) {
    if (!holding) {
      if (!fovRestored) { SB.add(0xC0).writeFloat(fovSaved); fovRestored = true; }
      return;
    }
    if (args[1].toInt32() !== 0) return;  // a teleport or reset, not the frame's camera
    args[0] = pose;  // __thiscall: [esp+4] is the Position*
    if (FOV_RAD !== null) SB.add(0xC0).writeFloat(FOV_RAD);
    swapped++;
  }
});
send({t: 0, phase: 'hold', start, target, fov: fovSaved});

const samples = [];
const sample = (label) => samples.push({t: (Date.now() - t0) / 1000, label, viewer: readPos(SB.add(8)),
                                        sought: readPos(SB.add(0x58)), fov: SB.add(0xC0).readFloat()});
setTimeout(() => sample('holding'), 2000);
setTimeout(() => sample('holding'), (HOLD_S - 1) * 1000);
setTimeout(() => {
  holding = false;  // the next set_viewer call restores the FOV
  sample('released');
  send({t: HOLD_S, phase: 'released', swapped});
}, HOLD_S * 1000);
for (const after of [0.1, 0.3, 1, 2, 4]) {
  setTimeout(() => sample(`+${after}s`), (HOLD_S + after) * 1000);
}
setTimeout(() => { listener.detach(); send({phase: 'done', samples}); }, (HOLD_S + 4.5) * 1000);
