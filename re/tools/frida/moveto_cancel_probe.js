// moveto_cancel_probe.js -- #3449: read the local player's MoveToManager and, when a
// move-to is in flight, cancel it ONCE on the render thread through the client's own
// CPhysicsObj::cancel_moveto (the call a retail movement key press reaches via
// CMotionInterp::DoMotion). Sends the state before and after.
//
//   player CPhysicsObj*        [0x444D68]
//   CPhysicsObj + 196          -> MovementManager*
//   MovementManager + 4        -> MoveToManager*  (MoveToManager + 0x154 == player)
//   MoveToManager + 0          movement_type (0 = Invalid)
//   MoveToManager + 0x110      previous_distance_time (double, Timer::cur_time units)
//   MoveToManager + 0x128      fail_progress_count
//   MoveToManager + 0x12C      sought_object_id
//   Timer::cur_time            double @ RVA 0x4379A8
//   CPhysicsObj::cancel_moveto RVA 0x110CC0, thiscall, no args (MovementManager::CancelMoveTo(0x36))
'use strict';
// #include _endscene.js

const m = Process.getModuleByName('acclient.exe');
const PLAYER_PP = m.base.add(0x444D68);
const CUR_TIME = m.base.add(0x4379A8);
const CANCEL_MOVETO = m.base.add(0x110CC0);
const CANCEL_PROLOGUE = '8b 89 c4 00 00 00 85 c9 74 07 6a 36';

function hex(p, n) {
  return Array.from(new Uint8Array(p.readByteArray(n))).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}

function state() {
  const p = PLAYER_PP.readPointer();
  if (p.isNull()) return { err: 'no player' };
  const mm = p.add(196).readPointer();
  if (mm.isNull()) return { err: 'no movement manager' };
  const mtm = mm.add(4).readPointer();
  if (mtm.isNull() || !mtm.add(0x154).readPointer().equals(p)) return { err: 'MoveToManager self-check failed' };
  const now = CUR_TIME.readDouble();
  return {
    player: p,
    movement_type: mtm.readU32(),
    fail_progress_count: mtm.add(0x128).readU32(),
    stalled_seconds: now - mtm.add(0x110).readDouble(),
    sought_object_id: '0x' + (mtm.add(0x12C).readU32() >>> 0).toString(16),
  };
}

let hook = null;
try {
  if (hex(CANCEL_MOVETO, 12) !== CANCEL_PROLOGUE) throw new Error('cancel_moveto prologue mismatch: ' + hex(CANCEL_MOVETO, 12));
  const cancel = new NativeFunction(CANCEL_MOVETO, 'void', ['pointer'], 'thiscall');
  const endScene = resolveEndScene();
  let done = false;
  hook = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      done = true;
      try {
        const before = state();
        if (before.err || before.movement_type === 0) {
          send({ type: 'result', cancelled: false, before: before });
          return;
        }
        cancel(before.player);
        const after = state();
        delete before.player;
        delete after.player;
        send({ type: 'result', cancelled: true, before: before, after: after });
      } catch (e) {
        send({ type: 'error', error: '' + e });
      }
    },
  });
  send({ type: 'ready', endscene: endSceneRva(endScene) });
} catch (e) {
  send({ type: 'error', error: '' + e });
}
