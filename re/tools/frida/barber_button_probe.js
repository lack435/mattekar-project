// barber_button_probe.js -- #2903 P0/P2: press an open retail barber page's Apply or Cancel the way a
// click does, through gmBarberUI::ListenToElementMessage with a synthetic message
// {element id, button element, 1}, on the page's own UI tick, and report whether the page hid.
// BUTTON below selects which. Apply sends FinishBarber (the look the page shows) to the server.
// Optionally advances the hair style first (ADVANCE_HAIR) so an Apply visibly changes the player.
'use strict';

const BUTTON = 'cancel';      // 'cancel' or 'apply'
const ADVANCE_HAIR = false;   // apply only: hair style + 1 before pressing

const base = Process.getModuleByName('acclient.exe').base;
const GLOBAL_MESSAGE = base.add(0xDF2B0);
const GLOBAL_PROLOGUE = [0x83, 0x7c, 0x24, 0x04, 0x03, 0x75, 0x0f];
const LISTEN = base.add(0xDFEF0);
const LISTEN_PROLOGUE = [0x81, 0xec, 0x48, 0x02, 0x00, 0x00, 0x53];
const SET_SELECTION = base.add(0xDFA80);
const IS_VISIBLE = base.add(0x603A0);
const PLAYER_SYSTEM = base.add(0x47119C);
const IDS = { apply: [0x100005A6, 0x61C], cancel: [0x100005A7, 0x620] };

function prologueOk(at, bytes) {
    const live = new Uint8Array(at.readByteArray(bytes.length));
    return bytes.every((b, i) => live[i] === b);
}

if (!prologueOk(GLOBAL_MESSAGE, GLOBAL_PROLOGUE) || !prologueOk(LISTEN, LISTEN_PROLOGUE)) {
    send({ error: 'prologue mismatch; nothing hooked' });
} else {
    const listen = new NativeFunction(LISTEN, 'void', ['pointer', 'pointer'], 'thiscall');
    const setSelection = new NativeFunction(SET_SELECTION, 'void', ['pointer', 'int'], 'thiscall');
    const isVisible = new NativeFunction(IS_VISIBLE, 'uint8', ['pointer'], 'thiscall');
    const message = Memory.alloc(64);
    let step = 0;
    Interceptor.attach(GLOBAL_MESSAGE, {
        onEnter() {
            if (step > 1) return;
            const page = this.context.ecx;
            try {
                if (step === 0) {
                    const visibleBefore = isVisible(page);
                    const state = PLAYER_SYSTEM.readPointer().add(0x2C).readPointer();
                    if (BUTTON === 'apply' && ADVANCE_HAIR) {
                        const choice = page.add(0x690);
                        const next = (state.add(0xF0).readS32() + 1) % choice.readS32();
                        state.add(0xF0).writeS32(next);
                        choice.add(4).writeS32(next);
                        setSelection(page, 1);
                    }
                    const [id, offset] = IDS[BUTTON];
                    message.writeByteArray(new Array(64).fill(0));
                    message.writeU32(id);
                    message.add(4).writePointer(page.add(offset).readPointer());
                    message.add(8).writeU32(1);
                    listen(page, message);
                    send({ pressed: BUTTON, visibleBefore, hairStyle: state.add(0xF0).readS32() });
                } else {
                    send({ visibleAfter: isVisible(page) });
                }
            } catch (e) {
                send({ error: String(e), step });
            }
            ++step;
        },
    });
    send({ hooked: true, button: BUTTON });
}
