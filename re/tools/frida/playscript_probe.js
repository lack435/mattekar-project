// Live probe: hook CPhysicsObj::play_script_internal and log every scripted-effect
// play as (object_id, script_id). Verifies the chorizite addresses before the C++
// bridge hook is written (re/chorizite README address-trust rule).
//
//   play_script(IDClass)   RVA 0x111800  (thin wrapper -> internal)
//   play_script(type,mod)  RVA 0x113D60  (resolves PScriptType via the object's
//                                         PhysicsScriptTable, calls internal)
//   play_script_internal   RVA 0x1117A0  (single funnel; hook target)
//
// Signature assumption (verified by this probe): thiscall, this = CPhysicsObj,
// arg0 = script DID (0x33......). Object id read from this+8 (LongHashData.id at
// CPhysicsObj+0; id at +8 -- same N_ID offset the bridge's object walk uses).

'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const INTERNAL = base.add(0x1117A0);

const seen = [];

Interceptor.attach(INTERNAL, {
    onEnter(args) {
        // thiscall via fastcall shim: ecx = this. Frida x86: this in this.context.ecx.
        const self = this.context.ecx;
        let objId = 0, scriptId = 0;
        try {
            objId = self.add(8).readU32();
            scriptId = args[0].toUInt32();
        } catch (e) { return; }
        const rec = { obj: '0x' + objId.toString(16), script: '0x' + scriptId.toString(16) };
        seen.push(rec);
        send({ type: 'play', obj: rec.obj, script: rec.script });
    }
});

rpc.exports = {
    drain() { const out = seen.slice(); seen.length = 0; return out; }
};

send({ type: 'ready' });
