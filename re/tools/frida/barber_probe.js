// barber_probe.js -- #2903 P0: catch gmBarberUI opening (RecvNotice_StartBarberNotice) and dump
// the barber page, the CharGenState it edits and its gmCG3DView preview object. Read-only.
// Run with run_frida_probe, then open the barber (ACE @barbershop, or a barber's offer).
'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const RECV_NOTICE = base.add(0xE1B50);          // gmBarberUI::RecvNotice_StartBarberNotice (this = +0x5F8)
const RECV_PROLOGUE = [0x8b, 0x44, 0x24, 0x40, 0x8b, 0x54, 0x24, 0x38];
const PLAYER_SYSTEM = base.add(0x47119C);

function prologueOk(at, bytes) {
    const live = new Uint8Array(at.readByteArray(bytes.length));
    return bytes.every((b, i) => live[i] === b);
}

function hex(v) { return '0x' + (v >>> 0).toString(16); }

function dump(barber, args) {
    const out = { barber: barber.toString(), vtable: hex(barber.readU32()), payload: args.map(hex) };
    const state = PLAYER_SYSTEM.readPointer().add(0x2C).readPointer();
    out.state = state.toString();
    out.heritage = state.add(0xD4).readU32();
    out.gender = state.add(0xD8).readU32();
    out.eyes = state.add(0xDC).readS32();
    out.nose = state.add(0xE0).readS32();
    out.mouth = state.add(0xE4).readS32();
    out.hairColor = state.add(0xE8).readS32();
    out.eyeColor = state.add(0xEC).readS32();
    out.hairStyle = state.add(0xF0).readS32();
    out.headgearStyle = state.add(0xF4).readS32();
    out.skinShade = state.add(0x148).readDouble();
    out.hairShade = state.add(0x150).readDouble();
    out.catalog = state.add(0x254).readPointer().toString();
    out.choices = [];
    for (let i = 0; i < 9; ++i) {
        const c = barber.add(0x690 + i * 24);
        out.choices.push([c.readS32(), c.add(4).readS32(), c.add(8).readS32(), c.add(12).readS32(),
                          c.add(16).readDouble()]);
    }
    out.partIndex = barber.add(0x654).readS32();
    out.curPart = barber.add(0x768).readS32();
    out.options = [0x624, 0x628, 0x62C].map((o) => barber.add(o).readPointer().toString());
    const view = barber.add(0x64C).readPointer();
    out.view = view.toString();
    if (!view.isNull()) {
        const obj = view.add(8).readPointer();
        out.previewObject = obj.toString();
        out.viewSetup = hex(view.add(0x40).readU32());
        if (!obj.isNull()) {
            const partArray = obj.add(16).readPointer();
            const setup = partArray.isNull() ? ptr(0) : partArray.add(84).readPointer();
            out.previewSetup = setup.isNull() ? null : hex(setup.add(40).readU32());
            out.previewParts = partArray.isNull() ? null : partArray.add(88).readU32();
        }
    }
    return out;
}

if (!prologueOk(RECV_NOTICE, RECV_PROLOGUE)) {
    send({ error: 'RecvNotice_StartBarberNotice prologue mismatch; not hooked' });
} else {
    Interceptor.attach(RECV_NOTICE, {
        onEnter() {
            this.barber = this.context.ecx.sub(0x5F8);
            const sp = this.context.esp;
            this.args = [];
            for (let i = 1; i <= 16; ++i) this.args.push(sp.add(i * 4).readU32());
        },
        onLeave() {
            try { send({ opened: dump(this.barber, this.args) }); }
            catch (e) { send({ error: String(e) }); }
        },
    });
    send({ hooked: RECV_NOTICE.toString() });
}

// gmBarberUI::ListenToGlobalMessage (thiscall(this, msg, arg), ret 8; msg 3 is the frame tick it
// rotates on): catches an already-open barber page, so the probe works after the barber opened too.
const GLOBAL_MESSAGE = base.add(0xDF2B0);
const GLOBAL_PROLOGUE = [0x83, 0x7c, 0x24, 0x04, 0x03, 0x75, 0x0f];
let dumped = false;
if (prologueOk(GLOBAL_MESSAGE, GLOBAL_PROLOGUE)) {
    const listener = Interceptor.attach(GLOBAL_MESSAGE, {
        onEnter() {
            if (dumped) return;
            dumped = true;
            try { send({ open: dump(this.context.ecx, []) }); }
            catch (e) { send({ error: String(e) }); }
        },
    });
    send({ hooked_global: GLOBAL_MESSAGE.toString() });
} else {
    send({ error: 'ListenToGlobalMessage prologue mismatch; not hooked' });
}
