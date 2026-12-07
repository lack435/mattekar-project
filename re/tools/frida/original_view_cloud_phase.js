// Separate cloud UV motion from outdoor Original View comparison captures.
// Use run_frida_probe while the parity capture runs. Detaching resumes the
// retail offset calculated by CPhysics on its next texture tick.
'use strict';

const client = Process.getModuleByName('acclient.exe').base;
const setTextureOffset = client.add(0x134f10);
const fromPhysicsTick = client.add(0x10a3b8);
if (setTextureOffset.readU32() !== 0x856c418b) {
    throw new Error('Unexpected CGfxObj::TexVelocity prologue');
}

const fixedU = 0.25;
const fixedV = -0.375;
const reported = new Set();
Interceptor.attach(setTextureOffset, {
    onEnter() {
        if (!this.returnAddress.equals(fromPhysicsTick)) {
            return;
        }
        const model = this.context.esi.readU32();
        if (model !== 0x010015b6 && (model < 0x01004c35 || model > 0x01004c3a)) {
            return;
        }
        const u = this.context.esp.add(4);
        const v = this.context.esp.add(8);
        if (!reported.has(model)) {
            reported.add(model);
            send({model: '0x' + model.toString(16), original: [u.readFloat(), v.readFloat()],
                fixed: [fixedU, fixedV]});
        }
        u.writeFloat(fixedU);
        v.writeFloat(fixedV);
    }
});
