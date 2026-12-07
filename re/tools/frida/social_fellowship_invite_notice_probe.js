// social_fellowship_invite_notice_probe.js -- ADR 0034 typed invitation hook proof.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const pstringCtor = new NativeFunction(
  BASE.add(0x08c3e0), 'pointer', ['pointer', 'pointer'], 'thiscall');
const pstringDtor = new NativeFunction(
  BASE.add(0x0011b0), 'void', ['pointer'], 'thiscall');
const sendRequest = new NativeFunction(
  BASE.add(0x2a75b0), 'int', ['pointer', 'uint32'], 'mscdecl');
let fired = false;

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (fired) return;
    fired = true;
    const value = Memory.alloc(Process.pointerSize);
    value.writePointer(NULL);
    const source = Memory.allocUtf8String('+InviteProbe');
    try {
      pstringCtor(value, source);
      const result = sendRequest(value, 0x12345678) & 0xff;
      send({type: 'social_fellowship_invite_notice', result: result});
    } finally {
      if (!value.readPointer().isNull()) pstringDtor(value);
    }
  },
});
send({type: 'social_fellowship_invite_notice_ready'});
