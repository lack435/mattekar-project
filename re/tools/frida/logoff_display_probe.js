// #1792: observe the retail display-mode query and device reset during logoff.
// Run with run_frida_probe(script_name="logoff_display_probe.js", collect_seconds=25),
// then send the bridge-native log_off while collection is running. Read-only: no client
// calls, injected failures, dialog dismissal, or device/window changes. Hooks unload
// with the probe. See re/offsets/display-reset.md for findings and interpretation.

'use strict';

const clientBase = Process.getModuleByName('acclient.exe').base;
const selectAddress = clientBase.add(0x1a2ef0);
const resetAddress = clientBase.add(0x1a3780);
const queryReturnAddress = clientBase.add(0x1a2f7c);
const maxEvents = 64;
let eventCount = 0;

function report(event) {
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

// Verified against the 2015 retail build, live 2026-09-27. Validate every client
// anchor BEFORE attaching anything. No d3d9.dll offsets: resolve its method below.
requireBytes(selectAddress, [0x81, 0xec, 0x94, 0, 0, 0, 0x8b, 0x84,
    0x24, 0x9c, 0, 0, 0, 0x53, 0x55, 0x56]);
requireBytes(resetAddress, [0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83,
    0xec, 0x4c, 0x53, 0x56, 0x8b, 0xd9, 0x57, 0x89, 0x5c]);
// mov edx,[Render manager]; mov eax,[edx+0x1c]; mov ecx,[eax].
requireBytes(clientBase.add(0x1a2f61), [0x8b, 0x15, 0x4c, 0x73, 0x86,
    0, 0x8b, 0x42, 0x1c, 0x8b, 0x08]);
// IDirect3D9 vtable slot 8, then an unconditional read of the output's Format.
requireBytes(clientBase.add(0x1a2f79), [0xff, 0x51, 0x20, 0x8b, 0x5c, 0x24, 0x30]);

const manager = clientBase.add(0x46734c).readPointer();
if (manager.isNull()) throw new Error('render manager is unavailable');
const direct3d = manager.add(0x1c).readPointer();
if (direct3d.isNull()) throw new Error('IDirect3D9 is unavailable');
const queryAddress = direct3d.readPointer().add(8 * Process.pointerSize).readPointer();
const messageBoxAddress = Process.getModuleByName('user32.dll').getExportByName('MessageBoxW');
const activeResets = new Map();

function presentation(address) {
    return {
        window: address.readPointer().toString(),
        width: address.add(4).readU32(),
        height: address.add(8).readU32(),
        fullscreen: address.add(12).readU8() !== 0,
        refreshRate: address.add(16).readU32(),
        colorBits: address.add(20).readU32()
    };
}

Interceptor.attach(resetAddress, {
    onEnter(args) {
        this.started = Date.now();
        activeResets.set(this.threadId, (activeResets.get(this.threadId) || 0) + 1);
        report({ event: 'reset_begin', thread: this.threadId,
            renderer: this.context.ecx.toString(), presentation: presentation(args[0]) });
    },
    onLeave(result) {
        const depth = activeResets.get(this.threadId) - 1;
        if (depth) activeResets.set(this.threadId, depth);
        else activeResets.delete(this.threadId);
        report({ event: 'reset_end', thread: this.threadId,
            succeeded: (result.toUInt32() & 0xff) !== 0, elapsedMs: Date.now() - this.started });
    }
});

Interceptor.attach(selectAddress, {
    onEnter(args) {
        this.backbufferOutput = args[1];
        this.depthFormatOutput = args[2];
        report({ event: 'select_begin', thread: this.threadId,
            renderer: this.context.ecx.toString(), presentation: presentation(args[0]) });
    },
    onLeave(result) {
        report({ event: 'select_end', thread: this.threadId,
            succeeded: (result.toUInt32() & 0xff) !== 0,
            backbufferFormat: this.backbufferOutput.readU32(),
            depthFormat: this.depthFormatOutput.readU32() });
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
        // On failure these words are NOT a valid mode: retail consumes them anyway.
        // Keep their raw values so a failure can be distinguished from a real low-bit mode.
        report({ event: 'adapter_display_mode', thread: this.threadId,
            adapter: this.adapter, hresult: result.toString(), valid: result.toInt32() >= 0,
            rawMode: Array.from(new Uint32Array(this.output.readByteArray(16))) });
    }
});

Interceptor.attach(messageBoxAddress, {
    onEnter(args) {
        if (!activeResets.has(this.threadId)) return;
        report({ event: 'reset_dialog', thread: this.threadId,
            title: args[2].isNull() ? '' : args[2].readUtf16String(),
            text: args[1].isNull() ? '' : args[1].readUtf16String() });
    }
});

report({ event: 'armed', pid: Process.id, direct3d: direct3d.toString(),
    getAdapterDisplayMode: queryAddress.toString() });
