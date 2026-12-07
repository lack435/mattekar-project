// barber_mutate_probe.js -- #2903 P0: drive an open retail barber page the way its hair spin button
// does (CharGenState hairStyle + m_tChoices[HAIR].iCurrentChoice, then SetSelection(HAIR)) and show
// that the gmCG3DView preview object's parts change; then put the original style back. Runs the
// calls on the barber's own UI tick (ListenToGlobalMessage), the game thread. Nothing is sent to the
// server (no Apply). Run with run_frida_probe while the barber is open (ACE @barbershop).
'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const GLOBAL_MESSAGE = base.add(0xDF2B0);
const GLOBAL_PROLOGUE = [0x83, 0x7c, 0x24, 0x04, 0x03, 0x75, 0x0f];
const SET_SELECTION = base.add(0xDFA80);
const SET_SELECTION_PROLOGUE = [0x81, 0xec, 0xe8, 0x01, 0x00, 0x00, 0x53, 0x55];
const PLAYER_SYSTEM = base.add(0x47119C);
const PART_HAIR = 1;

function prologueOk(at, bytes) {
    const live = new Uint8Array(at.readByteArray(bytes.length));
    return bytes.every((b, i) => live[i] === b);
}

function partDids(barber) {
    const obj = barber.add(0x64C).readPointer().add(8).readPointer();
    const partArray = obj.add(16).readPointer();
    const count = partArray.add(88).readU32();
    const parts = partArray.add(92).readPointer();
    const dids = [];
    for (let i = 0; i < count; ++i) {
        const part = parts.add(i * 4).readPointer();
        if (part.isNull()) { dids.push(0); continue; }
        let degrade = part.add(20).readU32();
        if (degrade > 16) degrade = 0;
        const gfx = part.add(32).readPointer().add(degrade * 4).readPointer();
        dids.push(gfx.isNull() ? 0 : gfx.add(40).readU32());
    }
    return dids;
}

if (!prologueOk(GLOBAL_MESSAGE, GLOBAL_PROLOGUE) || !prologueOk(SET_SELECTION, SET_SELECTION_PROLOGUE)) {
    send({ error: 'prologue mismatch; nothing hooked' });
} else {
    const setSelection = new NativeFunction(SET_SELECTION, 'void', ['pointer', 'int'], 'thiscall');
    let step = 0;
    let original = 0;
    let before = null;
    Interceptor.attach(GLOBAL_MESSAGE, {
        onEnter() {
            if (step > 3) return;
            const barber = this.context.ecx;
            const state = PLAYER_SYSTEM.readPointer().add(0x2C).readPointer();
            const choice = barber.add(0x690); // m_tChoices[0] = HAIR
            try {
                if (step === 0) {
                    original = state.add(0xF0).readS32();
                    const count = choice.readS32();
                    const next = (original + 1) % count;
                    before = partDids(barber);
                    state.add(0xF0).writeS32(next);
                    choice.add(4).writeS32(next);
                    setSelection(barber, PART_HAIR);
                    send({ step: 'advanced', original, next, count });
                } else if (step === 1) {
                    const after = partDids(barber);
                    const changed = [];
                    for (let i = 0; i < after.length; ++i) {
                        if (after[i] !== before[i]) changed.push([i, before[i].toString(16), after[i].toString(16)]);
                    }
                    send({ step: 'compared', changed, hairStyle: state.add(0xF0).readS32() });
                    state.add(0xF0).writeS32(original);
                    choice.add(4).writeS32(original);
                    setSelection(barber, PART_HAIR);
                } else if (step === 2) {
                    const restored = partDids(barber);
                    send({ step: 'restored', same: restored.every((d, i) => d === before[i]),
                           hairStyle: state.add(0xF0).readS32() });
                }
            } catch (e) {
                send({ error: String(e), step });
            }
            ++step;
        },
    });
    send({ hooked: true });
}
