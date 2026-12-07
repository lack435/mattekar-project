// Keep the live Shoushi inn portal cards at one phase for paired Original View
// captures. Run with run_frida_probe while the held camera capture runs.
'use strict';

const client = Process.getModuleByName('acclient.exe').base;
const update = client.add(0x11dcb0);
const physicsClock = client.add(0x4eee70);
const signature = [0x53, 0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x50, 0x57, 0x33, 0xff];
if (!signature.every((value, index) => update.add(index).readU8() === value)) {
    throw new Error('Unexpected ParticleEmitter update entry');
}

const innCell = 0xda5501eb;
const portalSetup = 0x020001b3;
const portalEmitter = 0x320002cd;
const portalOrigin = [102.017, 184.32, 21.937];
let selectedEmitter = null;
let heldTime = null;
let previousHash = null;
let samples = 0;

// Only the portal at the held inn bookmark. A cell or setup alone can contain
// other emitters, and the runtime object ID is allocated by the server.
function isInnPortal(owner) {
    if (owner.isNull() || owner.add(0x4c).readU32() !== innCell) {
        return false;
    }
    const parts = owner.add(0x10).readPointer();
    const setup = parts.isNull() ? ptr(0) : parts.add(0x54).readPointer();
    return !setup.isNull() && setup.add(0x28).readU32() === portalSetup &&
        portalOrigin.every((value, axis) => Math.abs(owner.add(0x84 + axis * 4).readFloat() - value) < 0.05);
}

function visualState(emitter, info) {
    const capacity = info.add(0x58).readU32();
    const slots = emitter.add(0x5c).readPointer();
    if (slots.isNull() || capacity === 0 || capacity > 128) {
        return null;
    }
    let count = 0;
    let hash = 2166136261;
    for (let index = 0; index < capacity; ++index) {
        const part = slots.add(index * Process.pointerSize).readPointer();
        if (part.isNull()) {
            continue;
        }
        ++count;
        for (const offset of [0x1c, 0x24, 0x28, 0x2c, 0x34, 0x38, 0x3c, 0x40, 0x44, 0x6c, 0x70, 0x74]) {
            hash = Math.imul(hash ^ part.add(offset).readU32(), 16777619) >>> 0;
        }
        const material = part.add(0xc0).readPointer();
        const alpha = material.isNull() ? 0 : material.add(0x18).readU32();
        hash = Math.imul(hash ^ alpha, 16777619) >>> 0;
    }
    return {count, hash};
}

Interceptor.attach(update, {
    onEnter() {
        const emitter = this.context.ecx;
        if (selectedEmitter !== null && !selectedEmitter.equals(emitter)) {
            return;
        }
        const info = emitter.add(0x50).readPointer();
        if (info.isNull() || info.add(0x28).readU32() !== portalEmitter ||
            !isInnPortal(emitter.add(4).readPointer()) || emitter.add(0x60).readU32() !== 0 ||
            emitter.add(0x70).readU32() === 0 || emitter.add(0x8c).readU32() !== 0) {
            return;
        }
        const now = physicsClock.readDouble();
        const previousUpdate = emitter.add(0x90).readDouble();
        if (!Number.isFinite(now) || !Number.isFinite(previousUpdate)) {
            return;
        }
        if (heldTime === null) {
            if (Math.abs(now - previousUpdate) > 0.25) {
                return;
            }
            selectedEmitter = emitter;
            heldTime = previousUpdate;
        }
        this.originalTime = now;
        this.emitter = emitter;
        this.info = info;
        physicsClock.writeDouble(heldTime);
    },
    onLeave(result) {
        if (this.originalTime === undefined) {
            return;
        }
        physicsClock.writeDouble(this.originalTime);
        const visual = result.toInt32() === 1 ? visualState(this.emitter, this.info) : null;
        if (visual === null) {
            send({type: 'portal_phase_invalid', samples});
            return;
        }
        ++samples;
        const changed = previousHash !== null && previousHash !== visual.hash;
        previousHash = visual.hash;
        if (samples === 1 || changed || samples % 300 === 0) {
            send({type: 'portal_phase', samples, count: visual.count,
                hash: visual.hash.toString(16), changed});
        }
    }
});
