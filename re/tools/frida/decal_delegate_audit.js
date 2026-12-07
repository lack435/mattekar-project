// Observe CLR delegate targets and exercise installed plugin commands. No plugin bodies.
'use strict';
// #include _endscene.js

// Resolve this CLR symbol against the running process before loading the probe.
// A caller can prepend its debugger-resolved address; no CLR build RVA is assumed.
if (typeof decalDelegateEntry === 'undefined') {
    throw new Error('Supply decalDelegateEntry from the running CLR symbol metadata');
}
const client = Process.getModuleByName('acclient.exe');
const clr = Process.getModuleByName('clr.dll');
const entry = ptr(decalDelegateEntry);
if (Process.pointerSize !== 4 || entry.compare(clr.base) < 0
    || entry.compare(clr.base.add(clr.size)) >= 0
    || entry.readU8() !== 0x68 || entry.add(1).readU32() !== 0x9C) {
    throw new Error('The resolved CLR conversion entry prologue differs');
}
let command = 'background';
const seen = new Set();

const addresses = {getCommunication: 0x16F230, chat: 0x1821A0, ctor: 0x2730, dtor: 0x11B0};
const prologues = {getCommunication: [0xA1, 0xFC, 0x17, 0x87, 0], chat: [0x83, 0xEC, 0x0C],
    ctor: [0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C], dtor: [0x56, 0x8B, 0x31, 0x83, 0xEE, 0x14]};
// Same chat ABI as the existing chat.js probe; installed entry bytes verified separately.
for (const [name, offset] of Object.entries(addresses)) {
    const bytes = prologues[name];
    const address = client.base.add(offset);
    let valid = bytes.every((value, index) => address.add(index).readU8() === value);
    // Real Decal installs its own chat interception jump at this exact entry.
    if (!valid && name === 'chat' && address.readU8() === 0xE9) {
        const destination = address.add(5).add(address.add(1).readS32());
        const module = Process.findModuleByAddress(destination);
        valid = module !== null && module.name.toLowerCase() === 'decal.dll';
    }
    if (!valid) {
        throw new Error('The client chat entry prologue differs: ' + name);
    }
}
const getCommunication = new NativeFunction(client.base.add(addresses.getCommunication), 'pointer', [], 'mscdecl');
const chat = new NativeFunction(client.base.add(addresses.chat), 'int', ['pointer', 'pointer', 'int'],
    {abi: 'thiscall', traps: 'all', exceptions: 'propagate'});
const ctor = new NativeFunction(client.base.add(addresses.ctor), 'void', ['pointer', 'pointer'], 'thiscall');
const dtor = new NativeFunction(client.base.add(addresses.dtor), 'void', ['pointer'], 'thiscall');
const commands = ['/vt testspell 27', '/vt testspell 2', '/ub', '/mt selectp Training Wand', '/goarrow'];
const endScene = resolveEndScene();
const listeners = [];
let stopped = false;
let deadline = null;
function stop(reason) {
    if (stopped) {
        return;
    }
    stopped = true;
    command = 'background';
    if (deadline !== null) {
        clearTimeout(deadline);
        deadline = null;
    }
    while (listeners.length) {
        listeners.pop().detach();
    }
    send({kind: 'complete', reason: reason});
}
let next = Date.now() + 1500;
try {
    // Validate every entry before attaching either listener.
    listeners.push(Interceptor.attach(entry, {
        onEnter() {
            // Observed optimized x86 CLR boundary: target in ECX, MethodTable in EDX.
            const target = this.context.ecx;
            if (target.compare(client.base) >= 0 && target.compare(client.base.add(client.size)) < 0
                && !seen.has(command + ':' + target + ':' + this.context.edx)) {
                seen.add(command + ':' + target + ':' + this.context.edx);
                send({kind: 'delegate', command: command, target: target.toString(),
                    methodTable: this.context.edx.toString()});
            }
        }
    }));
    listeners.push(Interceptor.attach(endScene, {
        onEnter() {
            if (stopped || Date.now() < next) {
                return;
            }
            try {
                const receiver = getCommunication();
                if (receiver.isNull()) {
                    return;
                }
                command = commands.shift();
                next = Date.now() + 2000;
                const text = Memory.allocUtf16String(command);
                const value = Memory.alloc(4);
                value.writePointer(NULL);
                ctor(value, text);
                try {
                    send({kind: 'command', command: command, result: chat(receiver, value, 0)});
                } finally {
                    dtor(value);
                }
            } catch (error) {
                stop('command_failed');
                throw error;
            } finally {
                command = 'background';
                if (!commands.length) {
                    stop('commands_complete');
                }
            }
        }
    }));
    deadline = setTimeout(() => stop('timeout'), 15000);
} catch (error) {
    stop('setup_failed');
    throw error;
}
send({kind: 'ready', entry: entry.toString()});
