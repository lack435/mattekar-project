// Optional background UI audit. Read a DAT-instantiated retail subtree; an explicit
// control request uses a hit-tested control's own virtual mouse callbacks, including
// its normal ghosted admission. It does not dispatch a UICommands action or move the
// OS pointer. This intentionally bypasses UIElementManager::CheckCursor, which calls
// Win32 SetCursor. Main-thread calls follow re/offsets/ui-layout-state.md.
'use strict';

const crawl = globalThis.UI_CRAWL || {root: 0x10000603};
const image = Process.getModuleByName('acclient.exe');
const base = image.base;
if (Process.pointerSize !== 4 || !base.equals(ptr('0x400000'))) throw Error('Unexpected client image');

function bytes(address, count) {
    return Array.from(new Uint8Array(address.readByteArray(count)))
        .map(value => value.toString(16).padStart(2, '0')).join('');
}

const guards = [
    [0x11FA0, '568bf1e828dcffffe8a37e020084c074'],
    [0x63C00, '83ec08538b5c24105557538bf9e88eff'],
    [0x603A0, 'a13ce0830085c0568bf1750432c05ec3'],
    [0x60CC0, '83ec0c8b0153568b7424188d54240c33'],
    [0x29FE00, '568bf18b86b000000085c074058b4020'],
    [0x29FE30, '568bf18b86b000000085c074058b4024'],
    [0x29FE60, '8b81840000002b417c40c39090909090'],
    [0x29FE70, '8b81880000002b818000000040c39090'],
    [0x59490, '53558b6c240c8b85a4000000d1e8a801'],
    [0x66830, '51a1408381005356578b3dfc31790089'],
    [0x11B0, '568b3183ee148d460450ff15f8317900'],
];
for (const [rva, expected] of guards) {
    if (bytes(base.add(rva), 16) !== expected) throw Error('UI crawl prologue mismatch: ' + rva.toString(16));
}

const child = new NativeFunction(base.add(0x63C00), 'pointer', ['pointer', 'uint32'], 'thiscall');
const visible = new NativeFunction(base.add(0x603A0), 'bool', ['pointer'], 'thiscall');
const attribute = new NativeFunction(base.add(0x60CC0), 'bool', ['pointer', 'uint32', 'pointer'], 'thiscall');
const geometry = [0x29FE00, 0x29FE30, 0x29FE60, 0x29FE70].map(rva =>
    new NativeFunction(base.add(rva), 'int32', ['pointer'], 'thiscall'));
const hitTest = new NativeFunction(base.add(0x59490), 'bool', ['pointer', 'int32', 'int32', 'pointer'], 'mscdecl');
const boolOut = Memory.alloc(4);
const hitOut = Memory.alloc(4);
const buttonTypes = new Set([1, 0xB, 0x10000001, 0x10000002, 0x10000003,
    0x10000004, 0x10000006, 0x10000035]);
// The option check box. Its label is its own text (UIElement_Text::GetText) and its
// checked value is the highlighted property 0x0E (re/offsets/ui-semantic-events.md).
const checkboxType = 0x10000035;
const getText = new NativeFunction(base.add(0x66830), 'pointer', ['pointer', 'pointer'], 'thiscall');
const destroyText = new NativeFunction(base.add(0x11B0), 'void', ['pointer'], 'thiscall');
const textOut = Memory.alloc(4);
const maximumLabelUnits = 1024;

function flag(element, property) {
    boolOut.writeU32(0);
    // The return says whether an instance/state property was found. Retail still
    // fills the out value with the property's default when that return is false.
    attribute(element, property, boolOut);
    return !!boolOut.readU8();
}

function checkboxLabel(element) {
    textOut.writePointer(ptr(0));
    try {
        getText(element, textOut);
        const text = textOut.readPointer();
        if (text.isNull()) return {label: null, label_truncated: false};
        let units = 0;
        while (units < maximumLabelUnits && text.add(units * 2).readU16()) ++units;
        // A label exactly at the bound is complete: it is truncated only when more text follows.
        const truncated = units === maximumLabelUnits && text.add(units * 2).readU16() !== 0;
        // Never end on a lone high surrogate when the bound cuts a pair.
        const last = units ? text.add((units - 1) * 2).readU16() : 0;
        const kept = truncated && last >= 0xD800 && last <= 0xDBFF ? units - 1 : units;
        return {label: text.readUtf16String(kept), label_truncated: truncated};
    } finally {
        if (!textOut.readPointer().isNull()) destroyText(textOut);
        textOut.writePointer(ptr(0));
    }
}

const user32 = Process.getModuleByName('user32.dll');
const getCursor = new NativeFunction(user32.getExportByName('GetCursorPos'), 'bool', ['pointer'], 'stdcall');
const getClip = new NativeFunction(user32.getExportByName('GetClipCursor'), 'bool', ['pointer'], 'stdcall');
const getCursorInfo = new NativeFunction(user32.getExportByName('GetCursorInfo'), 'bool', ['pointer'], 'stdcall');
const getForeground = new NativeFunction(user32.getExportByName('GetForegroundWindow'), 'pointer', [], 'stdcall');
const getCapture = new NativeFunction(user32.getExportByName('GetCapture'), 'pointer', [], 'stdcall');
function osState() {
    const point = Memory.alloc(8), clip = Memory.alloc(16), cursor = Memory.alloc(20);
    cursor.writeU32(20);
    if (!getCursor(point) || !getClip(clip) || !getCursorInfo(cursor)) throw Error('OS pointer query failed');
    return {point: [point.readS32(), point.add(4).readS32()],
        clip: [0, 4, 8, 12].map(offset => clip.add(offset).readS32()),
        foreground: getForeground().toString(), capture: getCapture().toString(),
        cursor: cursor.add(8).readPointer().toString()};
}

function rectangle(element) {
    const [x, y, width, height] = geometry.map(read => read(element));
    return [x, y, x + width, y + height];
}

function intersect(a, b) {
    return [Math.max(a[0], b[0]), Math.max(a[1], b[1]), Math.min(a[2], b[2]), Math.min(a[3], b[3])];
}

function describe(element) {
    // PDB-derived layout, checked against live GetChildRecursive identities before use.
    const graphic = element.add(0x98).readPointer();
    const type = element.add(0x2E8).readU32();
    const box = rectangle(element);
    let clip = box;
    let parent = element.add(0xAC).readPointer();
    for (let depth = 0; !parent.isNull(); ++depth) {
        if (depth >= 64) throw Error('UI ancestry exceeds bound');
        clip = intersect(clip, rectangle(parent));
        parent = parent.add(0xAC).readPointer();
    }
    const shown = visible(element) && clip[2] > clip[0] && clip[3] > clip[1];
    const checkbox = type === checkboxType;
    return {
        ...(checkbox ? checkboxLabel(element) : {label: null, label_truncated: false}),
        checked: checkbox ? flag(element, 0xE) : null,
        address: element.toString(), parent_address: element.add(0xAC).readPointer().toString(),
        id: element.add(0x2E4).readU32(), type, state: element.add(0x400).readU32(),
        image: graphic.isNull() ? 0 : graphic.add(4).readU32(),
        draw_mode: element.add(0xA8).readU32(), button: buttonTypes.has(type),
        pointer: !!element.add(0x541).readU8(),
        ghosted: buttonTypes.has(type) ? flag(element, 0xD) : null,
        visible: !!(element.add(0xA4).readU32() & 2), shown,
        box: shown ? box : [0, 0, 0, 0], clip: shown ? clip : [0, 0, 0, 0],
    };
}

function inventory(manager, root, shownOnly = false) {
    const data = manager.add(0x14).readPointer();
    const count = manager.add(0x1C).readU32();
    if (count > 65536 || (count && data.isNull())) throw Error('Invalid UI element array');
    const result = [];
    const rootAddress = root.toString();
    const paths = new Map();
    for (let index = 0; index < count; ++index) {
        const element = data.add(index * 4).readPointer();
        if (element.isNull()) continue;
        if (shownOnly && !visible(element)) continue;
        let ancestor = element;
        const path = [];
        for (let depth = 0; !ancestor.isNull(); ++depth) {
            if (depth >= 64) throw Error('UI ancestry exceeds bound');
            if (ancestor.toString() === rootAddress) {
                result.push(describe(element));
                paths.set(element.toString(), path.slice().reverse());
                break;
            }
            ancestor = ancestor.add(0xAC).readPointer();
            if (!ancestor.isNull()) path.push(ancestor.toString());
        }
    }
    const known = new Map(result.map(row => [row.address, row]));
    for (const row of result) {
        row.surface = rootAddress;
        row.ancestors = paths.get(row.address).map(address => {
            const parent = known.get(address);
            // Plain UIRegions need not be registered UIElements. Keep their
            // identity without reading UIElement-only fields from that address.
            return parent ? ['element', parent.id, parent.type] : ['region', address];
        });
    }
    return result;
}

function virtualCall(element, offset, argumentTypes, arguments_) {
    const target = element.readPointer().add(offset).readPointer();
    const range = Process.findRangeByAddress(target);
    if (target.compare(base) < 0 || target.compare(base.add(image.size)) >= 0 ||
        !range || !range.protection.includes('x')) throw Error('Unexpected UI callback');
    new NativeFunction(target, 'void', ['pointer', ...argumentTypes], 'thiscall')(element, ...arguments_);
}

let phase = 0, finishing = false, finished = false, pressed = false, wasOver = false, cancelRequested = false;
let pressAttempted = false;
let manager = ptr(0), screen = ptr(0), root = ptr(0), element = ptr(0);
let before = [], beforeOs = null, x = 0, y = 0;
let visibleBefore = [];
// With crawl.repeat the control is released and pressed again without leaving it, as a second click
// at the same cursor position does; `visibleBetween` is the screen between the two clicks.
let visibleBetween = null, repeat = null;
let viewportBefore = null;
let method = null;
const stages = [];

// A root ID can repeat across the screen (the Options window's Character page shares its ID with
// another window's element), so an optional `within` element scopes the root's lookup.
function resolveRoot(currentScreen) {
    if (crawl.within === undefined) return child(currentScreen, Number(crawl.root));
    const parent = child(currentScreen, Number(crawl.within));
    return parent.isNull() ? ptr(0) : child(parent, Number(crawl.root));
}

// A repeated control ID (every Character option check box shares one, every Config slider
// another) is selected by its exact observed label (a check box) or its exact observed box
// instead: exactly one control with this ID under the root must match. Never fall back to
// the first child with the ID.
const selecting = crawl.label !== undefined || crawl.box !== undefined;

function selectedControl(currentManager, currentRoot) {
    const data = currentManager.add(0x14).readPointer();
    const count = currentManager.add(0x1C).readU32();
    if (count > 65536 || (count && data.isNull())) throw Error('Invalid UI element array');
    const matches = [];
    for (let index = 0; index < count; ++index) {
        const candidate = data.add(index * 4).readPointer();
        if (candidate.isNull() || candidate.add(0x2E4).readU32() !== Number(crawl.element)) continue;
        if (crawl.label !== undefined && candidate.add(0x2E8).readU32() !== checkboxType) continue;
        let ancestor = candidate.add(0xAC).readPointer();
        for (let depth = 0; !ancestor.isNull() && !ancestor.equals(currentRoot); ++depth) {
            if (depth >= 64) throw Error('UI ancestry exceeds bound');
            ancestor = ancestor.add(0xAC).readPointer();
        }
        if (ancestor.isNull()) continue;
        if (crawl.label !== undefined) {
            const text = checkboxLabel(candidate);
            if (!text.label_truncated && text.label === crawl.label) matches.push(candidate);
        } else if (visible(candidate) && rectangle(candidate).every((value, at) => value === Number(crawl.box[at]))) {
            matches.push(candidate);
        }
    }
    if (matches.length > 1) throw Error('Control selection is ambiguous in this root');
    return matches.length ? matches[0] : ptr(0);
}

function currentElement() {
    if (element.isNull()) return ptr(0);
    const currentManager = base.add(0x43E03C).readPointer();
    const currentScreen = currentManager.isNull() ? ptr(0) : currentManager.add(0x9C).readPointer();
    if (currentScreen.isNull()) return ptr(0);
    const currentRoot = resolveRoot(currentScreen);
    if (currentRoot.isNull()) return ptr(0);
    if (!selecting) return child(currentRoot, Number(crawl.element));
    try {
        return selectedControl(currentManager, currentRoot);
    } catch (error) {
        // An ambiguous or unreadable tree no longer holds the selected control.
        return ptr(0);
    }
}

function release(cancelled) {
    if (!currentElement().equals(element) || element.isNull()) {
        pressed = false;
        return;
    }
    // Cancel leaves the button before releasing, so its normal admission declines
    // the click. Never call a callback on an element a prior callback destroyed.
    if (cancelled) virtualCall(element, 0x54, ['bool'], [0]);
    if (pressed) {
        virtualCall(element, 0x64, ['uint32', 'uint32', 'uint32'], [x, y, 7]);
        pressed = false;
    }
    if (currentElement().equals(element)) virtualCall(element, 0x54, ['bool'], [wasOver ? 1 : 0]);
}

function finish(error) {
    if (finishing || finished) return;
    // Inventory calls can yield to cleanup's RPC thread. Block re-entry now, but
    // do not let cleanup unload this probe until the terminal report is sent.
    finishing = true;
    try {
        // A control may replace the screen or close its owning page. Re-resolve the
        // manager/root instead of calling through pointers from before the action.
        const currentManager = base.add(0x43E03C).readPointer();
        const currentScreen = currentManager.isNull() ? ptr(0) : currentManager.add(0x9C).readPointer();
        const currentRoot = currentScreen.isNull() ? ptr(0) : resolveRoot(currentScreen);
        send({probe: 'ui_crawl', source: 'stock', method,
            root: Number(crawl.root), label: crawl.label === undefined ? null : crawl.label,
              box: crawl.box === undefined ? null : crawl.box, point: [x, y], before, stages,
            after: currentRoot.isNull() ? [] : inventory(currentManager, currentRoot),
            visible_before: visibleBefore,
            visible_after: currentScreen.isNull() ? [] : inventory(currentManager, currentScreen, true).filter(row => row.shown),
            visible_between: visibleBetween, repeat, press_attempted: pressAttempted,
            viewport_before: viewportBefore,
            viewport_after: currentScreen.isNull() ? null : [geometry[2](currentScreen), geometry[3](currentScreen)],
            os_before: beforeOs, os_after: osState(), error,
            first_frame: 'unverified', pixels: 'unverified'});
    } catch (reportError) {
        // #6715: a report that cannot be built still ends the probe with exactly one
        // observation, which names the failure, instead of leaving cleanup to time out.
        // The OS state is still read after the sequence, so a changed pointer is reported too.
        let osAfter = null;
        let osError = '';
        try {
            osAfter = osState();
        } catch (readError) {
            osError = '; OS state unread: ' + String(readError);
        }
        send({probe: 'ui_crawl', source: 'stock', method, root: Number(crawl.root), stages,
            os_before: beforeOs, os_after: osAfter,
            error: (error ? error + '; ' : '') + 'terminal report failed: ' + String(reportError) + osError,
            first_frame: 'unverified', pixels: 'unverified'});
    } finally {
        finished = true;
    }
}

Interceptor.attach(base.add(0x11FA0), {
    onEnter() {
        this.crawlPhase = -1;
          if (finishing || finished) return;
        try {
            if (cancelRequested) {
                release(true);
                finish('Capture cancelled before the control sequence completed');
                return;
            }
            if (phase === 0) {
                beforeOs = osState();
                manager = base.add(0x43E03C).readPointer();
                if (manager.isNull()) throw Error('No UI manager');
                if (crawl.activate === true && !manager.add(0x24C).readPointer().isNull()) {
                    throw Error('Retail UI already holds pointer capture');
                }
                screen = manager.add(0x9C).readPointer();
                if (screen.isNull()) throw Error('No UI screen');
                viewportBefore = [geometry[2](screen), geometry[3](screen)];
                root = resolveRoot(screen);
                if (root.isNull()) throw Error('Requested UI root is unavailable');
                if (root.add(0x2E4).readU32() !== Number(crawl.root)) throw Error('UI descriptor layout mismatch');
                before = inventory(manager, root);
                visibleBefore = inventory(manager, screen, true).filter(row => row.shown);
                method = 'inventory';
                if (crawl.element === undefined) {
                    finish(null);
                    return;
                }
                element = selecting ? selectedControl(manager, root) : child(root, Number(crawl.element));
                if (element.isNull() || element.add(0x2E4).readU32() !== Number(crawl.element)) {
                    throw Error('Requested control is unavailable');
                }
                const initial = describe(element);
                if (!selecting && before.filter(row => row.id === initial.id).length !== 1) {
                    throw Error('Control ID is ambiguous in this root');
                }
                if (!initial.pointer || !initial.shown) throw Error('Control does not take the pointer or is not shown');
                x = Math.floor((initial.clip[0] + initial.clip[2]) / 2);
                y = Math.floor((initial.clip[1] + initial.clip[3]) / 2);
                  if (crawl.point !== undefined) {
                      if (!crawl.box || crawl.activate !== true || !Array.isArray(crawl.point) ||
                          crawl.point.length !== 2 || !crawl.point.every(Number.isInteger)) {
                          throw Error('Invalid explicit control point');
                      }
                      [x, y] = crawl.point;
                      if (x < initial.clip[0] || x >= initial.clip[2] || y < initial.clip[1] || y >= initial.clip[3]) {
                          throw Error('Control point is outside its shown clip');
                      }
                  }
                hitOut.writePointer(ptr(0));
                hitTest(screen, x, y, hitOut);
                if (!hitOut.readPointer().equals(element)) throw Error('Control is covered or does not admit the pointer');
                method = 'hit_test';
                if (crawl.activate !== true) {
                    finish(null);
                    return;
                }
                wasOver = !!(element.add(0xA4).readU32() & 1);
                virtualCall(element, 0x54, ['bool'], [1]);
                method = 'hit_tested_control_callback';
            } else if (phase === 1) {
                if (!currentElement().equals(element)) throw Error('Control changed before its press');
                  const currentManager = base.add(0x43E03C).readPointer();
                  const currentScreen = currentManager.isNull() ? ptr(0) : currentManager.add(0x9C).readPointer();
                  hitOut.writePointer(ptr(0));
                  if (!currentScreen.isNull()) hitTest(currentScreen, x, y, hitOut);
                  if (!hitOut.readPointer().equals(element)) throw Error('Control is covered before its press');
                pressAttempted = true;
                pressed = true;
                virtualCall(element, 0x60, ['uint32', 'uint32', 'uint32'], [x, y, 7]);
            } else if (phase === 2 && crawl.repeat === true) {
                // Release over the control and stay over it.
                if (!currentElement().equals(element)) throw Error('Control removed during its pointer sequence');
                virtualCall(element, 0x64, ['uint32', 'uint32', 'uint32'], [x, y, 7]);
                pressed = false;
            } else if (phase === 3) {
                const currentManager = base.add(0x43E03C).readPointer();
                const currentScreen = currentManager.isNull() ? ptr(0) : currentManager.add(0x9C).readPointer();
                visibleBetween = currentScreen.isNull() ? [] :
                    inventory(currentManager, currentScreen, true).filter(row => row.shown);
                // A real second click lands on whatever is now under the cursor.
                hitOut.writePointer(ptr(0));
                if (!currentElement().equals(element) || currentScreen.isNull()) {
                    // Never call back into an element the first click destroyed.
                    repeat = 'control removed by the first click';
                    finish(null);
                    return;
                }
                hitTest(currentScreen, x, y, hitOut);
                if (!hitOut.readPointer().equals(element)) {
                    repeat = 'control covered after the first click';
                    virtualCall(element, 0x54, ['bool'], [wasOver ? 1 : 0]);
                    finish(null);
                    return;
                }
                repeat = 'pressed';
                pressed = true;
                virtualCall(element, 0x60, ['uint32', 'uint32', 'uint32'], [x, y, 7]);
            } else if (phase === 2 || phase === 4) {
                release(false);
            }
            this.crawlPhase = phase++;
        } catch (error) {
            release(true);
            finish(String(error));
        }
    },
    onLeave() {
          if (finishing || finished || this.crawlPhase < 0) return;
        try {
            const last = crawl.repeat === true ? 4 : 2;
            // A first click that removed its own control is reported by the next phase.
            if (this.crawlPhase === 2 && !currentElement().equals(element)) return;
            if (this.crawlPhase < last) {
                if (!currentElement().equals(element)) throw Error('Control removed during its pointer sequence');
                stages.push({phase: ['hover', 'pressed', 'released', 'pressed_again'][this.crawlPhase],
                             control: describe(element)});
            } else {
                finish(null);
            }
        } catch (error) {
            release(true);
            finish(String(error));
        }
    },
});

rpc.exports.cleanup = function () {
    if (finished) return true;
    cancelRequested = true;
    // Cleanup is queued to the same client pump, never called from Frida's RPC
    // thread. A stalled pump reports failure instead of pretending it released.
    // A terminal report already being built is waited for (up to 30 s, inside the
    // collector's cleanup bound): unloading then would lose it (#6715).
    return new Promise(resolve => {
        const started = Date.now();
        const timer = setInterval(() => {
            const waited = Date.now() - started;
            if (finished || waited >= 30000 || (waited >= 5000 && !finishing)) {
                clearInterval(timer);
                resolve(finished && !pressed);
            }
        }, 20);
    });
};
