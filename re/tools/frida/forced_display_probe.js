// #3473: observe a bridge-forced display change (Device::ForceDisplayResolution ->
// ChangePresentation -> ResetDevice) end to end. Run with
// run_frida_probe(script_name="forced_display_probe.js", collect_seconds=N) while
// starting or stopping PIE, so the bridge forces a new in-world size. Read-only apart from
// one TestCooperativeLevel call on the client's own thread when a force begins. No
// injected failures, dialog dismissal, or window changes. Hooks unload with the probe.
// See re/offsets/display-reset.md.

'use strict';

const clientBase = Process.getModuleByName('acclient.exe').base;
const forceAddress = clientBase.add(0x3a990);
const changeAddress = clientBase.add(0x3a510);
const selectAddress = clientBase.add(0x1a2ef0);
const resetAddress = clientBase.add(0x1a3780);
const queryReturnAddress = clientBase.add(0x1a2f7c);
const maxEvents = 200;
let eventCount = 0;

function report(event) {
    event.ms = Date.now();
    if (eventCount < maxEvents) send(event);
    else if (eventCount === maxEvents) send({ event: 'event_limit', limit: maxEvents });
    ++eventCount;
}

function requireBytes(address, expected) {
    const actual = new Uint8Array(address.readByteArray(expected.length));
    if (expected.some((value, index) => actual[index] !== value)) {
        throw new Error('client signature mismatch at ' + address);
    }
}

// Validate every client anchor BEFORE attaching anything.
requireBytes(forceAddress, [0x8b, 0x54, 0x24, 0x08, 0x8a, 0x44, 0x24, 0x04]);
// mov eax,[Render*]; sub esp,0x68; test eax,eax
requireBytes(changeAddress, [0xa1, 0x4c, 0x73, 0x86, 0, 0x83, 0xec, 0x68, 0x85, 0xc0]);
requireBytes(selectAddress, [0x81, 0xec, 0x94, 0, 0, 0, 0x8b, 0x84,
    0x24, 0x9c, 0, 0, 0, 0x53, 0x55, 0x56]);
requireBytes(resetAddress, [0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83,
    0xec, 0x4c, 0x53, 0x56, 0x8b, 0xd9, 0x57, 0x89, 0x5c]);
requireBytes(clientBase.add(0x1a2f61), [0x8b, 0x15, 0x4c, 0x73, 0x86,
    0, 0x8b, 0x42, 0x1c, 0x8b, 0x08]);
requireBytes(clientBase.add(0x1a2f79), [0xff, 0x51, 0x20, 0x8b, 0x5c, 0x24, 0x30]);

const manager = clientBase.add(0x46734c).readPointer();
if (manager.isNull()) throw new Error('render manager is unavailable');
const direct3d = manager.add(0x1c).readPointer();
if (direct3d.isNull()) throw new Error('IDirect3D9 is unavailable');
const renderer = clientBase.add(0x470340).readPointer();
if (renderer.isNull()) throw new Error('render device is unavailable');
const device = renderer.add(0x468).readPointer();
if (device.isNull()) throw new Error('IDirect3DDevice9 is unavailable');
// d3d9 methods resolved from the live interfaces, never a d3d9.dll offset.
const queryAddress = direct3d.readPointer().add(8 * Process.pointerSize).readPointer();
const deviceVtable = device.readPointer();
const testCooperativeLevel = new NativeFunction(
    deviceVtable.add(3 * Process.pointerSize).readPointer(), 'int', ['pointer'], 'stdcall');
const deviceResetAddress = deviceVtable.add(16 * Process.pointerSize).readPointer();
const messageBoxAddress = Process.getModuleByName('user32.dll').getExportByName('MessageBoxW');
let forceThread = 0;

function presentation(address) {
    return {
        width: address.add(4).readU32(),
        height: address.add(8).readU32(),
        fullscreen: address.add(12).readU8() !== 0
    };
}

function hex(value) {
    return '0x' + (value >>> 0).toString(16);
}

Interceptor.attach(forceAddress, {
    onEnter(args) {
        forceThread = this.threadId;
        this.started = Date.now();
        // The client's own thread, between frames: the device is safe to ask here.
        const cooperative = testCooperativeLevel(device);
        report({ event: 'force_begin', thread: this.threadId, force: args[0].toUInt32() & 0xff,
            width: args[1].toUInt32(), height: args[2].toUInt32(),
            deviceLost: renderer.add(0xad).readU8(), testCooperativeLevel: hex(cooperative) });
    },
    onLeave() {
        report({ event: 'force_end', thread: this.threadId, elapsedMs: Date.now() - this.started,
            deviceLost: renderer.add(0xad).readU8(), testCooperativeLevel: hex(testCooperativeLevel(device)) });
        forceThread = 0;
    }
});

Interceptor.attach(changeAddress, {
    onEnter() { report({ event: 'change_presentation_begin', thread: this.threadId }); },
    onLeave(result) {
        report({ event: 'change_presentation_end', thread: this.threadId,
            succeeded: (result.toUInt32() & 0xff) !== 0 });
    }
});

Interceptor.attach(resetAddress, {
    onEnter(args) {
        this.started = Date.now();
        report({ event: 'reset_begin', thread: this.threadId, presentation: presentation(args[0]) });
    },
    onLeave(result) {
        report({ event: 'reset_end', thread: this.threadId,
            succeeded: (result.toUInt32() & 0xff) !== 0, elapsedMs: Date.now() - this.started });
    }
});

Interceptor.attach(selectAddress, {
    onLeave(result) {
        report({ event: 'select_buffer_formats', thread: this.threadId,
            succeeded: (result.toUInt32() & 0xff) !== 0 });
    }
});

Interceptor.attach(queryAddress, {
    onEnter(args) {
        this.relevant = this.returnAddress.equals(queryReturnAddress);
        if (!this.relevant) return;
        this.adapter = args[1].toUInt32();
        this.output = args[2];
    },
    onLeave(result) {
        if (!this.relevant) return;
        report({ event: 'adapter_display_mode', thread: this.threadId, adapter: this.adapter,
            hresult: hex(result.toInt32()), valid: result.toInt32() >= 0,
            rawMode: Array.from(new Uint32Array(this.output.readByteArray(16))) });
    }
});

let resetCalls = 0;
Interceptor.attach(deviceResetAddress, {
    onEnter() { this.relevant = forceThread === this.threadId; },
    onLeave(result) {
        if (!this.relevant) return;
        // Retail retries D3DERR_DEVICELOST every 200 ms; report the first few and every 10th.
        ++resetCalls;
        if (resetCalls <= 3 || resetCalls % 10 === 0) {
            report({ event: 'device_reset', thread: this.threadId, call: resetCalls,
                hresult: hex(result.toInt32()) });
        }
    }
});

Interceptor.attach(messageBoxAddress, {
    onEnter(args) {
        report({ event: 'message_box', thread: this.threadId,
            duringForce: forceThread === this.threadId,
            title: args[2].isNull() ? '' : args[2].readUtf16String(),
            text: args[1].isNull() ? '' : args[1].readUtf16String() });
    },
    onLeave(result) {
        report({ event: 'message_box_end', thread: this.threadId, result: result.toInt32() });
    }
});

// Not TestCooperativeLevel here: this is Frida's thread, and the device is single-threaded.
report({ event: 'armed', pid: Process.id, deviceLost: renderer.add(0xad).readU8() });
