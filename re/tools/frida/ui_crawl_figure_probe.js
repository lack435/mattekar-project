// Optional background UI audit (#6421). Hide one shown retail element for a bounded time, then show it again, so a
// frame captured meanwhile shows the screen without what the element draws (the examination window's figure). The
// element's own SetVisible (its vtable slot 0x18, re/offsets/ui-layout-state.md) is called on the client's main
// thread, from the frame hook, both ways. Configured by globalThis.UI_CRAWL_HIDE = {root, element, hold_ms}.
'use strict';

const config = globalThis.UI_CRAWL_HIDE;
const image = Process.getModuleByName('acclient.exe');
const base = image.base;
if (Process.pointerSize !== 4 || !base.equals(ptr('0x400000'))) throw Error('Unexpected client image');
if (!config || !(config.hold_ms > 0 && config.hold_ms <= 5000)) throw Error('Expected a root, an element and hold_ms');

function bytes(address, count) {
    return Array.from(new Uint8Array(address.readByteArray(count)))
        .map(value => value.toString(16).padStart(2, '0')).join('');
}

for (const [rva, expected] of [
    [0x11FA0, '568bf1e828dcffffe8a37e020084c074'],
    [0x63C00, '83ec08538b5c24105557538bf9e88eff'],
    [0x603A0, 'a13ce0830085c0568bf1750432c05ec3'],
]) {
    if (bytes(base.add(rva), 16) !== expected) throw Error('UI figure probe prologue mismatch: ' + rva.toString(16));
}

const child = new NativeFunction(base.add(0x63C00), 'pointer', ['pointer', 'uint32'], 'thiscall');
const visible = new NativeFunction(base.add(0x603A0), 'bool', ['pointer'], 'thiscall');

function find() {
    const manager = base.add(0x43E03C).readPointer();
    const screen = manager.isNull() ? ptr(0) : manager.add(0x9C).readPointer();
    if (screen.isNull()) return ptr(0);
    const root = child(screen, Number(config.root));
    if (root.isNull()) return ptr(0);
    const found = child(root, Number(config.element));
    return !found.isNull() && found.add(0x2E4).readU32() === Number(config.element) ? found : ptr(0);
}

function setVisible(element, show) {
    const target = element.readPointer().add(0x18).readPointer();
    const range = Process.findRangeByAddress(target);
    if (target.compare(base) < 0 || target.compare(base.add(image.size)) >= 0 ||
        !range || !range.protection.includes('x')) throw Error('Unexpected SetVisible target');
    new NativeFunction(target, 'void', ['pointer', 'bool'], 'thiscall')(element, show ? 1 : 0);
}

let state = 'waiting', element = ptr(0), hiddenAt = 0;

function finish(result) {
    state = 'finished';
    send({probe: 'ui_crawl_figure', ...result});
}

Interceptor.attach(base.add(0x11FA0), {
    onEnter() {
        if (state === 'finished') return;
        try {
            if (state === 'waiting') {
                element = find();
                if (element.isNull()) throw Error('Requested element is unavailable');
                if (!visible(element)) throw Error('Requested element is not shown');
                setVisible(element, false);
                hiddenAt = Date.now();
                state = 'hidden';
                send({probe: 'ui_crawl_figure', phase: 'hidden', at_ms: hiddenAt});
            } else if (Date.now() - hiddenAt >= config.hold_ms) {
                // Show only the element that was hidden; one a later call destroyed is not called back.
                const current = find();
                if (!current.equals(element)) throw Error('Element changed while hidden');
                setVisible(element, true);
                finish({phase: 'shown', hidden_at_ms: hiddenAt, shown_at_ms: Date.now(), error: null});
            }
        } catch (error) {
            // An element this probe hid is shown again, once, if it is still the same live element.
            let restored = state !== 'hidden';
            if (!restored) {
                try {
                    if (find().equals(element)) {
                        setVisible(element, true);
                        restored = true;
                    }
                } catch (_) {
                    restored = false;
                }
            }
            finish({phase: 'error', hidden_at_ms: hiddenAt, error: String(error), restored});
        }
    },
});
