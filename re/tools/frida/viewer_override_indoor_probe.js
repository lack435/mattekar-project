// P3 indoors spike (#2892): can an outside pose in a dungeon EnvCell drive the retail camera?
//
// viewer_override_probe.js holds an outdoor pose by swapping set_viewer's Position*. Indoors,
// SmartBox::RenderNormalMode starts portal rendering from SmartBox.viewer_cell (+0x50), which
// update_viewer (0x453D80) sets to its own sweep's cell right after set_viewer returns. So:
//   - update_viewer entry: resolve the pose's cell with the client's own
//     CPhysicsObj::AdjustPosition (0x512850; __cdecl Position*, Vector3* low_pt, CObjCell** out,
//     int dont_create_cells, int search_cells), starting from the player's cell, as update_viewer
//     itself does for an indoor player; write the resolved id into the pose;
//   - update_viewer exit: call set_viewer(pose, 0) after the client's own call (the bridge's
//     MinHook owns set_viewer's prologue, so Frida calls through it instead of attaching over
//     it; the bridge passes through when it is not holding), then viewer_cell = the resolved cell.
// Phase 1 (OVERRIDE_S) does all three; phase 2 (POSE_ONLY_S) swaps the pose but leaves
// viewer_cell to the client, to show why the cell matters; then it lets go.
'use strict';

const OFFSET_M = [6.0, 0.0, 1.5];  // from the player, landblock axes
const YAW_DEG = 90.0;              // about Z from identity (identity looks along +Y)
const OVERRIDE_S = 8;
const POSE_ONLY_S = 8;

const base = Process.getModuleByName('acclient.exe').base;
const A = (va) => base.add(va - 0x400000);
const SET_VIEWER = A(0x452C80);
const UPDATE_VIEWER = A(0x453D80);
const SB = A(0x83DA58).readPointer();
const VT = A(0x797910);
const CAMERA_SPHERE = A(0x83DC14);  // update_viewer's low_pt for its own AdjustPosition calls

function check(p, bytes, name) {
  const actual = Array.from(new Uint8Array(p.readByteArray(bytes.length)));
  if (actual.join() !== bytes.join()) { send({error: name + ' prologue mismatch', actual}); throw new Error(name); }
}
check(UPDATE_VIEWER, [0x81, 0xEC, 0x74, 0x01, 0x00, 0x00], 'update_viewer');
const setViewer = new NativeFunction(SET_VIEWER, 'void', ['pointer', 'pointer', 'int'], 'thiscall');
const adjust = new NativeFunction(A(0x512850), 'int', ['pointer', 'pointer', 'pointer', 'int', 'int'], 'mscdecl');

function frameMatrix(q) {  // Frame::cache 0x535B30
  const [w, x, y, z] = q;
  const x2 = x + x, y2 = y + y, z2 = z + z;
  const wx = w * x2, wy = w * y2, wz = w * z2, xy = x * y2, xz = x * z2, yy = y * y2, yz = y * z2, zz = z * z2;
  const xx = 1.0 - x * x2;
  return [1.0 - yy - zz, xy + wz, xz - wy, xy - wz, xx - zz, yz + wx, xz + wy, yz - wx, xx - yy];
}
function writePos(p, cell, q, o) {
  p.writePointer(VT);
  p.add(4).writeU32(cell);
  q.forEach((v, i) => p.add(8 + 4 * i).writeFloat(v));
  frameMatrix(q).forEach((v, i) => p.add(24 + 4 * i).writeFloat(v));
  o.forEach((v, i) => p.add(60 + 4 * i).writeFloat(v));
}

const player = SB.add(0xF8).readPointer();
const playerCell = player.add(0x4C).readU32();
const po = [0, 1, 2].map(i => player.add(0x48 + 60 + 4 * i).readFloat());
const half = YAW_DEG * Math.PI / 360;
const q = [Math.cos(half), 0, 0, Math.sin(half)];
const origin = po.map((v, i) => v + OFFSET_M[i]);
const pose = Memory.alloc(72), query = Memory.alloc(72), out = Memory.alloc(4);
writePos(pose, playerCell, q, origin);

let phase = 'override';
let cell = ptr(0);
let resolvedId = 0, resolveFails = 0, swapped = 0, cellWrites = 0;
const t0 = Date.now();
const uv = Interceptor.attach(UPDATE_VIEWER, {
  onEnter() {
    cell = ptr(0);
    if (phase === 'off') return;
    const startCell = SB.add(0xF8).readPointer().add(0x4C).readU32();
    writePos(query, startCell, q, origin);
    out.writePointer(ptr(0));
    if (adjust(query, CAMERA_SPHERE, out, 0, 1) && !out.readPointer().isNull()) {
      cell = out.readPointer();
      resolvedId = query.add(4).readU32();
      pose.add(4).writeU32(resolvedId);
    } else {
      resolveFails++;
    }
  },
  onLeave() {
    if (phase === 'off' || cell.isNull()) return;
    setViewer(SB, pose, 0);
    swapped++;
    if (phase === 'override') { SB.add(0x50).writePointer(cell); cellWrites++; }
  }
});
const snap = (label) => ({t: (Date.now() - t0) / 1000, label, viewerCell: SB.add(12).readU32().toString(16),
  viewerCellPtrId: SB.add(0x50).readPointer().isNull() ? 0 : SB.add(0x50).readPointer().add(0x28).readU32().toString(16),
  viewerOrigin: [0, 1, 2].map(i => SB.add(8 + 60 + 4 * i).readFloat())});
send({phase: 'start', playerCell: playerCell.toString(16), po, origin, q});
setTimeout(() => send(snap('override')), 3000);
setTimeout(() => { phase = 'pose_only'; send({resolvedId: resolvedId.toString(16), resolveFails, swapped, cellWrites}); }, OVERRIDE_S * 1000);
setTimeout(() => send(snap('pose_only')), (OVERRIDE_S + 3) * 1000);
setTimeout(() => { phase = 'off'; }, (OVERRIDE_S + POSE_ONLY_S) * 1000);
setTimeout(() => { send(snap('released +2s')); uv.detach(); send({phase: 'done', swapped, cellWrites, resolveFails}); },
  (OVERRIDE_S + POSE_ONLY_S + 2) * 1000);
