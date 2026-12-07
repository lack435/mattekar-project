// social_fellowship_invite_abort_probe.js -- ADR 0034 typed invitation expiry proof.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const abortConfirmation = new NativeFunction(
  MOD.base.add(0x2a3280), 'int', ['int', 'uint32'], 'mscdecl');
let fired = false;

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (fired) return;
    fired = true;
    const result = abortConfirmation(4, 0x12345678) & 0xff;
    send({type: 'social_fellowship_invite_abort', result: result});
  },
});
send({type: 'social_fellowship_invite_abort_ready'});
