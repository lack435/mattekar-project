// Read-only trace for #2019: run immediately after a fresh mailbox-entered launch.
// Reports input-idle samples and the caller of CPlayerSystem::LogOffCharacter.
// A normal account reproduces the logout; the local admin character may be exempt.
'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const idleTick = base.add(0x165f90);
const logoff = base.add(0x1642c0);

function requireBytes(address, bytes) {
    for (let index = 0; index < bytes.length; ++index) {
        if (address.add(index).readU8() !== bytes[index]) {
            throw new Error('Prologue mismatch at ' + address);
        }
    }
}
requireBytes(idleTick, [0x83, 0xec, 0x18, 0x53, 0x55]);
requireBytes(logoff, [0x56, 0x8b, 0xf1, 0x6a, 0x00]);

function sample() {
    const manager = base.add(0x437ff4).readPointer();
    const now = base.add(0x4379a8).readDouble();
    const last = manager.isNull() ? null : manager.add(0x10).readDouble();
    return { now, last, elapsed: last === null ? null : now - last };
}

let lastReport = 0;
let logoffCalls = 0;
Interceptor.attach(idleTick, {
    onEnter() {
        if (Date.now() - lastReport >= 5000) {
            lastReport = Date.now();
            send({ event: 'idle_tick', logoffCalls, ...sample() });
        }
    }
});
Interceptor.attach(logoff, {
    onEnter(args) {
        ++logoffCalls;
        if (logoffCalls <= 5) {
            send({
                event: 'logoff', caller: this.returnAddress.toString(),
                immediate: args[0].toInt32(), ...sample()
            });
        }
    }
});
send({ event: 'armed', ...sample() });
