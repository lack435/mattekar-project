// original_view_gpu_probe.js -- ADR 0022 P0 live D3D9 adapter identity.
'use strict';

const D3DADAPTER_DEFAULT = 0;

function comMethod(object, slot, returnType, argumentTypes) {
  const address = object.readPointer().add(slot * Process.pointerSize).readPointer();
  return new NativeFunction(address, returnType,
    ['pointer'].concat(argumentTypes), 'stdcall');
}

function readFixedAnsi(address, length) {
  const bytes = new Uint8Array(address.readByteArray(length));
  let end = bytes.indexOf(0);
  if (end < 0) end = length;
  return String.fromCharCode.apply(null, Array.from(bytes.slice(0, end)));
}

let finished = false;

// #include _endscene.js

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter(args) {
    if (finished) return;
    finished = true;
    try {
      const device = args[0];
      const creation = Memory.alloc(16);
      const getCreationParameters = comMethod(device, 9, 'int32', ['pointer']);
      const creationHr = getCreationParameters(device, creation);
      if (creationHr < 0) throw new Error('GetCreationParameters failed: ' + creationHr);

      const direct3dOut = Memory.alloc(Process.pointerSize);
      direct3dOut.writePointer(ptr(0));
      const getDirect3D = comMethod(device, 6, 'int32', ['pointer']);
      const direct3dHr = getDirect3D(device, direct3dOut);
      if (direct3dHr < 0) throw new Error('GetDirect3D failed: ' + direct3dHr);
      const direct3d = direct3dOut.readPointer();

      const adapterOrdinal = creation.readU32();
      const identifier = Memory.alloc(1200);
      identifier.writeByteArray(new Uint8Array(1200));
      const getAdapterIdentifier = comMethod(direct3d, 5, 'int32',
        ['uint', 'uint', 'pointer']);
      const identifierHr = getAdapterIdentifier(direct3d, adapterOrdinal, 0, identifier);
      if (identifierHr < 0) throw new Error('GetAdapterIdentifier failed: ' + identifierHr);
      const getAdapterCount = comMethod(direct3d, 4, 'uint', []);
      const release = comMethod(direct3d, 2, 'uint', []);

      send({
        type: 'original_view_gpu_result',
        ok: true,
        device: device.toString(),
        adapterOrdinal: adapterOrdinal,
        adapterCount: getAdapterCount(direct3d),
        deviceType: creation.add(4).readU32(),
        focusWindow: creation.add(8).readPointer().toString(),
        behaviorFlags: creation.add(12).readU32(),
        driver: readFixedAnsi(identifier, 512),
        description: readFixedAnsi(identifier.add(512), 512),
        deviceName: readFixedAnsi(identifier.add(1024), 32),
        vendorId: identifier.add(1064).readU32(),
        deviceId: identifier.add(1068).readU32(),
        subsystemId: identifier.add(1072).readU32(),
        revision: identifier.add(1076).readU32(),
        defaultAdapterConstant: D3DADAPTER_DEFAULT
      });
      release(direct3d);
    } catch (e) {
      send({type: 'original_view_gpu_error', error: String(e)});
    }
  }
});

send({type: 'original_view_gpu_ready', endScene: endScene.toString(),
  endSceneRva: endSceneRva(endScene)});
