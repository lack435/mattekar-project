// Observe the transform requested by VTank's managed delegate, then exercise it
// on the render thread with probe-owned buffers. No game state is changed.
'use strict';

// #include _endscene.js

const client = Process.getModuleByName('acclient.exe');
const entry = client.base.add(0x526c0);
const page = Process.findRangeByAddress(entry);
const first = Instruction.parse(entry);
if (!page || page.protection.indexOf('x') < 0 ||
    ['mov', 'push', 'sub', 'fld'].indexOf(first.mnemonic) < 0) {
    throw new Error('Unexpected transform entry prologue or page protection');
}
send({kind: 'ready', pid: Process.id, rva: '0x526c0', prologue: first.mnemonic});

function floats(address, count) {
    const values = [];
    for (let index = 0; index < count; ++index) {
        values.push(address.add(index * 4).readFloat());
    }
    return values;
}

let count = 0;
Interceptor.attach(entry, {
    onEnter(args) {
        if (count >= 8) {
            return;
        }
        ++count;
        this.output = args[0];
        this.stack = this.context.esp;
        this.record = {kind: 'frame', index: count, receiver: this.context.ecx.toString(),
            caller: this.returnAddress.toString(), output: args[0].toString(), input: args[1].toString()};
        try {
            this.record.frame = floats(this.context.ecx, 16);
            this.record.point = floats(args[1], 3);
        } catch (error) {
            this.record.readError = String(error);
        }
    },
    onLeave(result) {
        if (!this.record) {
            return;
        }
        try {
            this.record.transformed = floats(this.output, 3);
            this.record.returned = result.toString();
            this.record.stackDelta = this.context.esp.sub(this.stack).toInt32();
        } catch (error) {
            this.record.returnError = String(error);
        }
        send(this.record);
    }
});

const transform = new NativeFunction(entry, 'pointer',
    ['pointer', 'pointer', 'pointer'], 'thiscall');
const rotationEntry = client.base.add(0x135dc0);
const rotationPage = Process.findRangeByAddress(rotationEntry);
const rotationFirst = Instruction.parse(rotationEntry);
if (!rotationPage || rotationPage.protection.indexOf('x') < 0 ||
    ['mov', 'push', 'sub', 'fld'].indexOf(rotationFirst.mnemonic) < 0) {
    throw new Error('Unexpected frame rotation entry prologue or protection');
}
const setRotation = new NativeFunction(rotationEntry, 'void',
    ['pointer', 'float', 'float', 'float', 'float'], 'thiscall');
const frame = Memory.alloc(64);
const input = Memory.alloc(16);
const output = Memory.alloc(16);
function writeFloats(address, values) {
    values.forEach((value, index) => address.add(index * 4).writeFloat(value));
}
let exercised = false;
Interceptor.attach(resolveEndScene(), {
    onEnter() {
        if (exercised) {
            return;
        }
        exercised = true;
        const cases = [
            {name: 'translation', q: [1, 0, 0, 0], m: [1, 0, 0, 0, 1, 0, 0, 0, 1]},
            {name: 'rotation', q: [Math.SQRT1_2, 0, 0, Math.SQRT1_2],
                m: [0, -1, 0, 1, 0, 0, 0, 0, 1]},
            {name: 'matrix-order', q: [1, 0, 0, 0], m: [1, 2, 3, 4, 5, 6, 7, 8, 9]}
        ];
        for (const example of cases) {
            writeFloats(frame, example.q.concat(example.m, [10, 20, 30]));
            writeFloats(input, [12, 23, 34, 7]);
            writeFloats(output, [0, 0, 0, -99]);
            const result = transform(frame, output, input);
            send({kind: 'controlled', name: example.name, frame: floats(frame, 16),
                point: floats(input, 4), transformed: floats(output, 4),
                returnsOutput: result.equals(output)});
        }
        for (const quaternion of [[1, 0, 0, 0], [Math.SQRT1_2, Math.SQRT1_2, 0, 0],
            [Math.SQRT1_2, 0, Math.SQRT1_2, 0], [Math.SQRT1_2, 0, 0, Math.SQRT1_2],
            [0.5, -0.5, 0.5, -0.5]]) {
            writeFloats(frame, new Array(13).fill(0).concat([10, 20, 30]));
            setRotation(frame, quaternion[0], quaternion[1], quaternion[2], quaternion[3]);
            send({kind: 'rotation-cache', quaternion: quaternion, frame: floats(frame, 16)});
        }
    }
});
