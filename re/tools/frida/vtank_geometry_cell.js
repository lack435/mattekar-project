// Read-only call-boundary survey for the cell lookup requested by VTank.
// No client calls, instruction replacement, or game-state writes.
'use strict';

const client = Process.getModuleByName('acclient.exe');
const entry = client.base.add(0x133af0);
const page = Process.findRangeByAddress(entry);
const first = Instruction.parse(entry);
if (!page || page.protection.indexOf('x') < 0 ||
    ['mov', 'push', 'sub', 'cmp'].indexOf(first.mnemonic) < 0) {
    throw new Error('Unexpected cell lookup entry prologue or protection');
}
send({kind: 'ready', pid: Process.id, rva: '0x133af0', prologue: first.mnemonic});

let count = 0;
Interceptor.attach(entry, {
    onEnter(args) {
        const caller = Process.findModuleByAddress(this.returnAddress);
        if (count >= 12 || (caller && caller.name.toLowerCase() === 'acclient.exe')) {
            return;
        }
        this.record = {kind: 'cell', index: ++count, cell: args[0].toUInt32(),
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
                // Bounded data snapshot only. Interpret fields after paired observations.
                const size = 0x110;
                const range = Process.findRangeByAddress(result);
                if (!range || range.protection.indexOf('r') < 0 ||
                    result.add(size).compare(range.base.add(range.size)) > 0) {
                    throw new Error('Returned cell does not have a readable bounded data range');
                }
                this.record.words = [];
                for (let offset = 0; offset < size; offset += 4) {
                    this.record.words.push(result.add(offset).readU32());
                }
            } catch (error) {
                this.record.readError = String(error);
            }
        }
        send(this.record);
    }
});
