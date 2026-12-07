// Read-only probe: does CPartArray::DoObjDescChanges (RVA 0x119D40) run for a world object's
// appearance updates (creation and SetVisualDesc's from-default path), and does its receiver
// lead to the object id the SetTextureMap registry keys on (CPartArray.owner +4 -> id +8)?
// Used to place the bridge's texture-override registry reset (#3816 follow-up).
const base = Process.getModuleByName('acclient.exe').base;
const targets = {
    'CPartArray::DoObjDescChanges': 0x119D40,
    'CPartArray::DoObjDescChangesFromDefault': 0x119FB0,
    'CPhysicsObj::DoObjDescChangesFromDefault': 0x110480,
};
for (const [name, rva] of Object.entries(targets)) {
    const bytes = new Uint8Array(base.add(rva).readByteArray(12));
    send({ prologue: name, rva: '0x' + rva.toString(16),
        bytes: Array.from(bytes).map(b => b.toString(16).padStart(2, '0')).join(' ') });
}
{
    const bytes = new Uint8Array(base.add(0x51F80).readByteArray(12));
    send({ prologue: 'SmartBox::UpdateVisualDesc', rva: '0x51f80',
        bytes: Array.from(bytes).map(b => b.toString(16).padStart(2, '0')).join(' ') });
}
Interceptor.attach(base.add(0x51F80), {
    onEnter() {
        let id = 0;
        try { const obj = this.context.esp.add(4).readPointer(); id = obj.isNull() ? 0 : obj.add(8).readU32(); } catch (e) {}
        send({ visualDescEvent: '0x' + (id >>> 0).toString(16) });
    },
});
let fromDefaultDepth = 0;
Interceptor.attach(base.add(0x119FB0), {
    onEnter() { fromDefaultDepth++; },
    onLeave() { fromDefaultDepth--; },
});
Interceptor.attach(base.add(0x119D40), {
    onEnter(args) {
        const partArray = this.context.ecx;
        const objDesc = this.context.esp.add(4).readPointer();
        let owner = ptr(0), id = 0;
        try { owner = partArray.add(4).readPointer(); id = owner.isNull() ? 0 : owner.add(8).readU32(); } catch (e) {}
        let tm = -1, ap = -1, sp = -1;
        try { sp = objDesc.add(16).readS32(); tm = objDesc.add(28).readS32(); ap = objDesc.add(40).readS32(); } catch (e) {}
        send({ apply: '0x' + (id >>> 0).toString(16), fromDefault: fromDefaultDepth > 0,
            partArray: partArray.toString(), owner: owner.toString(),
            subpalettes: sp, textureMaps: tm, partChanges: ap,
            tid: Process.getCurrentThreadId() });
    },
});
send({ ready: true });
