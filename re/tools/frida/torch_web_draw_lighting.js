// Read-only: fixed-function state for the static dungeon web GfxObj, including deferred draws.
'use strict';
// #include _endscene.js
const base = Process.getModuleByName('acclient.exe').base;
const partDraw = base.add(0x10E270);
const subsetDraw = base.add(0x19DA60);
const signature = Array.from(new Uint8Array(partDraw.readByteArray(7)));
if (signature.join(',') !== '86,139,241,246,70,28,1') {
    throw new Error('CPhysicsPart::Draw prologue mismatch');
}
// The bridge's version-checked device-rebuild entry may already own this jump.
if (subsetDraw.readU8() !== 0xE9 && subsetDraw.readU8() !== 0x83) {
    throw new Error('RenderMeshSubset entry mismatch');
}
const meshes = new Set();
const groups = new Map();
let activeWeb = 0;
let installed = false;
let sampled = 0;
function method(object, slot, returns, args) {
    return new NativeFunction(object.readPointer().add(slot * Process.pointerSize).readPointer(), returns, args, 'stdcall');
}
Interceptor.attach(partDraw, { onEnter() {
    const array = this.context.ecx.add(32).readPointer();
    if (array.isNull()) return;
    const gfx = array.readPointer();
    if (!gfx.isNull() && gfx.add(0x28).readU32() === 0x0100093B) {
        meshes.add(gfx.add(108).readPointer().toString());
    }
}});
Interceptor.attach(subsetDraw, {
    onEnter(args) {
        this.web = meshes.has(args[4].toString());
        if (this.web) ++activeWeb;
    },
    onLeave() { if (this.web) --activeWeb; },
});
Interceptor.attach(resolveEndScene(), { onEnter(args) {
    if (installed) return;
    installed = true;
    const device = args[0];
    const getState = method(device, 58, 'int', ['pointer', 'uint', 'pointer']);
    const getMaterial = method(device, 50, 'int', ['pointer', 'pointer']);
    const getEnabled = method(device, 54, 'int', ['pointer', 'uint', 'pointer']);
    const getLight = method(device, 52, 'int', ['pointer', 'uint', 'pointer']);
    const value = Memory.alloc(4), material = Memory.alloc(68), light = Memory.alloc(104);
    Interceptor.attach(device.readPointer().add(82 * Process.pointerSize).readPointer(), { onEnter(drawArgs) {
        if (!activeWeb || sampled >= 24) return;
        ++sampled;
        const states = {};
        for (const [name, id] of Object.entries({lighting:137, ambient:139, diffuseSource:145, ambientSource:147,
            emissiveSource:148, sourceBlend:19, destBlend:20, alphaTest:15, alphaRef:24, cull:22})) {
            getState(drawArgs[0], id, value); states[name] = value.readU32();
        }
        getMaterial(drawArgs[0], material);
        states.material = Array.from({length:17}, (_, index) => material.add(index * 4).readFloat());
        method(device, 90, 'int', ['pointer', 'pointer'])(device, value);
        states.fvf = value.readU32();
        const bufferOut = Memory.alloc(Process.pointerSize), offset = Memory.alloc(4), stride = Memory.alloc(4);
        if (method(device, 101, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer'])(
            device, 0, bufferOut, offset, stride) === 0 && !bufferOut.readPointer().isNull()) {
            const buffer = bufferOut.readPointer(), bits = Memory.alloc(Process.pointerSize);
            if (method(buffer, 11, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint'])(buffer, 0, 0, bits, 0x10) === 0) {
                const first = drawArgs[2].toInt32() + drawArgs[3].toInt32();
                states.vertices = Array.from({length:Math.min(4, drawArgs[4].toInt32())}, (_, index) => {
                    const at = bits.readPointer().add(offset.readU32() + (first + index) * stride.readU32());
                    return {normal:[12,16,20].map(field => at.add(field).readFloat()), color:at.add(24).readU32()};
                });
                method(buffer, 12, 'int', ['pointer'])(buffer);
            }
            method(buffer, 2, 'uint', ['pointer'])(buffer);
        }
        states.lights = [];
        for (let index = 0; index < 8; ++index) {
            if (getEnabled(drawArgs[0], index, value) !== 0 || !value.readU32()) continue;
            if (getLight(drawArgs[0], index, light) !== 0) continue;
            states.lights.push({index, type:light.readU32(), data:Array.from({length:25},
                (_, field) => light.add(4 + field * 4).readFloat())});
        }
        const key = JSON.stringify(states);
        const previous = groups.get(key);
        groups.set(key, {state:states, draws:(previous ? previous.draws : 0) + 1});
    }});
}});
setTimeout(() => send({meshes:Array.from(meshes), sampled, groups:Array.from(groups.values())}), 3000);
