// Passive runtime boundaries only; no plugin method bodies or client calls.
// The caller supplies decalDelegateEntry from this process's live CLR symbols.
'use strict';

const client = Process.getModuleByName('acclient.exe');
const clr = Process.getModuleByName('clr.dll');
if (Process.pointerSize !== 4 || !globalThis.decalDelegateEntry) {
    throw new Error('Expected x86 and a live-resolved CLR delegate entry');
}
const delegateEntry = ptr(globalThis.decalDelegateEntry);
if (delegateEntry.compare(clr.base) < 0 || delegateEntry.compare(clr.base.add(clr.size)) >= 0) {
    throw new Error('The resolved delegate entry is outside clr.dll');
}
const delegateInstruction = Instruction.parse(delegateEntry);
if (['push', 'mov', 'sub', 'jmp'].indexOf(delegateInstruction.mnemonic) < 0) {
    throw new Error('Unexpected CLR delegate entry prologue');
}

const entries = new Set();
let samples = 0;
Interceptor.attach(delegateEntry, {
    onEnter(args) {
        if (samples++ < 3) {
            send({kind: 'delegate-boundary', stack0: args[0].toString(), stack1: args[1].toString(),
                ecx: this.context.ecx.toString(), edx: this.context.edx.toString()});
        }
        const candidates = [this.context.ecx, args[0], this.context.edx];
        const target = candidates.find(value => value.compare(client.base) >= 0 &&
            value.compare(client.base.add(client.size)) < 0);
        if (!target) {
            return;
        }
        const key = target.toString();
        if (!entries.has(key) && entries.size < 64) {
            entries.add(key);
            send({kind: 'delegate', rva: target.sub(client.base).toString(),
                ecx: this.context.ecx.toString(), edx: this.context.edx.toString(),
                stack0: args[0].toString(), stack1: args[1].toString()});
        }
    }
});

function floats(address, count) {
    const result = [];
    for (let index = 0; index < count; ++index) {
        result.push(address.add(index * 4).readFloat());
    }
    return result;
}

function fromPlugin(address) {
    const caller = Process.findModuleByAddress(address);
    return !caller || caller.name.toLowerCase() !== 'acclient.exe';
}

let frames = 0;
Interceptor.attach(client.base.add(0x526c0), {
    onEnter(args) {
        if (frames >= 6 || !fromPlugin(this.returnAddress)) {
            return;
        }
        this.record = {kind: 'plugin-frame', index: ++frames,
            receiver: this.context.ecx.toString(), caller: this.returnAddress.toString()};
        this.output = args[0];
        this.stack = this.context.esp;
        try {
            this.record.frame = floats(this.context.ecx, 16);
            this.record.point = floats(args[1], 3);
        } catch (error) {
            this.record.readError = String(error);
        }
    },
    onLeave(result) {
        if (this.record) {
            try {
                this.record.transformed = floats(this.output, 3);
                this.record.returnsOutput = result.equals(this.output);
                this.record.stackDelta = this.context.esp.sub(this.stack).toInt32();
            } catch (error) {
                this.record.readError = String(error);
            }
            send(this.record);
        }
    }
});

let cells = 0;
Interceptor.attach(client.base.add(0x133af0), {
    onEnter(args) {
        if (cells >= 8 || !fromPlugin(this.returnAddress)) {
            return;
        }
        this.record = {kind: 'plugin-cell', index: ++cells, cell: args[0].toUInt32(),
            caller: this.returnAddress.toString()};
        this.stack = this.context.esp;
    },
    onLeave(result) {
        if (!this.record) {
            return;
        }
        this.record.returned = result.toString();
        this.record.stackDelta = this.context.esp.sub(this.stack).toInt32();
        if (!result.isNull()) {
            try {
                const range = Process.findRangeByAddress(result);
                if (!range || range.protection.indexOf('r') < 0 ||
                    result.add(0x110).compare(range.base.add(range.size)) > 0) {
                    throw new Error('Returned cell is outside a readable bounded range');
                }
                this.record.words = [];
                for (let offset = 0; offset < 0x110; offset += 4) {
                    this.record.words.push(result.add(offset).readU32());
                }
            } catch (error) {
                this.record.readError = String(error);
            }
        }
        send(this.record);
    }
});
send({kind: 'ready', pid: Process.id, delegateEntry: delegateEntry.toString()});
