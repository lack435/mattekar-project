// external_range_probe.js -- walk away from an open ground container on the
// client render thread so ADR 0017 can certify the native range-close edge.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const SETMOTION = m.base.add(0x18C140);
const PLAYER_PP = m.base.add(0x444D68);
const ACCMDINTERP_VTABLE = m.base.add(0x3E4BD0);
const WALK_FORWARD = 0x45000005;
const HOLD_MS = 8000;
const fSetMotion = new NativeFunction(
  SETMOTION, 'void', ['pointer', 'uint32', 'int'], 'thiscall');

function bytesOfPointer(value) {
  const v = value.toUInt32();
  return [v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff]
    .map(b => ('0' + b.toString(16)).slice(-2)).join(' ');
}

function findInstance() {
  const player = PLAYER_PP.readPointer();
  const pattern = bytesOfPointer(ACCMDINTERP_VTABLE);
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try { hits = Memory.scanSync(range.base, range.size, pattern); } catch (e) { continue; }
    for (const hit of hits) {
      try {
        if (hit.address.readPointer().equals(ACCMDINTERP_VTABLE) &&
            hit.address.add(8).readPointer().equals(player)) return hit.address;
      } catch (e) {}
    }
  }
  return NULL;
}

// #include _endscene.js

const instance = findInstance();
if (instance.isNull()) {
  send({ type: 'error', error: 'ACCmdInterp instance not found' });
} else {
  let started = 0;
  let stopped = false;
  try {
    const endScene = resolveEndScene();
    Interceptor.attach(endScene, {
      onEnter() {
        if (stopped) return;
        try {
          if (!started) {
            fSetMotion(instance, WALK_FORWARD, 1);
            started = Date.now();
            send({ type: 'motion', state: 'on', instance: instance.toString() });
          } else if (Date.now() - started >= HOLD_MS) {
            fSetMotion(instance, WALK_FORWARD, 0);
            stopped = true;
            send({ type: 'motion', state: 'off', elapsed_ms: Date.now() - started });
          }
        } catch (e) {
          stopped = true;
          send({ type: 'error', error: String(e) });
        }
      }
    });
  } catch (e) {
    send({ type: 'error', error: String(e) });
  }
}
