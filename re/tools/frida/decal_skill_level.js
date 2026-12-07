// Observed client boundary used by VTank's spell-range getter. No plugin bodies.
'use strict';
// #include _endscene.js

const client = Process.getModuleByName('acclient.exe');
const entry = client.base.add(0x192B40);
if (Process.pointerSize !== 4 || entry.readU8() !== 0x8B
    || entry.add(1).readU8() !== 0x49 || entry.add(2).readU8() !== 0x64) {
    throw new Error('The observed skill-level entry prologue differs');
}
let receiver = null;
let controlled = false;
let completed = false;
let samples = 0;
Interceptor.attach(client.base.add(0x192980), {
    onEnter(args) {
        this.observe = this.returnAddress.equals(client.base.add(0x192B51));
        if (this.observe) {
            this.skill = args[0].readU32();
        }
    },
    onLeave(result) {
        if (this.observe && !result.isNull()) {
            send({kind: 'stored-level', skill: this.skill,
                first: result.add(0x0C).readU32(), second: result.add(0x10).readU32()});
        }
    }
});
Interceptor.attach(entry, {
    onEnter(args) {
        if (samples++ >= 80) {
            return;
        }
        this.output = args[1];
        this.stack = this.context.esp;
        this.record = {kind: controlled ? 'control' : 'observed',
            receiver: this.context.ecx.toString(), skill: args[0].toUInt32(),
            before: this.output.readS32()};
        if (!controlled) {
            receiver = this.context.ecx;
        }
    },
    onLeave(result) {
        if (this.record) {
            this.record.success = result.toInt32();
            this.record.after = this.output.readS32();
            this.record.stackDelta = this.context.esp.sub(this.stack).toInt32();
            send(this.record);
        }
    }
});

const inquire = new NativeFunction(entry, 'int', ['pointer', 'uint', 'pointer'], 'thiscall');
const endScene = resolveEndScene();
Interceptor.attach(endScene, {
    onEnter() {
        if (completed || receiver === null) {
            return;
        }
        completed = true;
        controlled = true;
        try {
            // Read-only queries, once each, on the client's render/main thread.
            for (const skill of [34, 33, 31, 32, 1, 0xFFFFFFFF]) {
                const output = Memory.alloc(4);
                output.writeS32(-99);
                const success = inquire(receiver, skill, output);
                send({kind: 'control-result', skill: skill, success: success, value: output.readS32()});
            }
        } finally {
            controlled = false;
        }
    }
});
send({kind: 'ready', entry: entry.toString(), endScene: endScene.toString()});
