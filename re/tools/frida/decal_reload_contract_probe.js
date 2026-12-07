// decal_reload_contract_probe.js -- read-only ADR 0022 P0 reload preflight.
//
// Records the exact live plugin helper ABI, saved EndScene/Reset targets, and
// device-vtable ownership that the bridge's fail-closed reload transaction
// accepts. It never writes a pointer or invokes a plugin helper.
'use strict';

let listener = null;
let completed = false;

function hex(address, count) {
  return Array.from(new Uint8Array(address.readByteArray(count)))
    .map(b => ('0' + b.toString(16)).slice(-2)).join(' ');
}

function owner(address) {
  const module = Process.findModuleByAddress(address);
  return module ? module.name + '+0x' + address.sub(module.base).toString(16) : null;
}

function prefixMatches(address, bytes) {
  return hex(address, bytes.split(' ').length) === bytes;
}

function inside(module, address, count) {
  const offset = address.sub(module.base).toInt32();
  return offset >= 0 && offset + count <= module.size;
}

function main() {
  const plugin = Process.getModuleByName('Inject.dll');
  const d3d9 = Process.getModuleByName('d3d9.dll');
  const hook = plugin.getExportByName('HookVTable');
  const unhook = plugin.getExportByName('UnhookVTable');
  const savedEndAddress = plugin.getExportByName('EndSceneO');
  const savedResetAddress = savedEndAddress.sub(Process.pointerSize);
  const endTarget = savedEndAddress.readPointer();
  const resetTarget = savedResetAddress.readPointer();
  const hookPrefix = '8b 44 24 04 53 55 8b 6c 24 18 8b 08 8b 44 24 10 39 2c 81 8d 1c 81 74';
  const unhookPrefix = '8b 44 24 04 53 57 8b 08 8b 44 24 10 8b 1c 81 8d 3c 81 3b 5c 24 18 75';
  const helpersInImage = inside(plugin, hook, 0x64) && inside(plugin, unhook, 0x52);
  const hookRetA = helpersInImage ? hook.add(0x5a).readU8() : null;
  const hookRetB = helpersInImage ? hook.add(0x63).readU8() : null;
  const unhookRet = helpersInImage ? unhook.add(0x51).readU8() : null;
  const helpersSupported = plugin.size === 0x6b000 && helpersInImage &&
    prefixMatches(hook, hookPrefix) && prefixMatches(unhook, unhookPrefix) &&
    hookRetA === 0xc3 && hookRetB === 0xc3 && unhookRet === 0xc3;
  if (!helpersSupported) {
    completed = true;
    send({
      type: 'decal_reload_contract', supported: false,
      reason: 'unsupported helper layout; detour was not instrumented',
      plugin: { size: plugin.size, path: plugin.path },
      hook: { address: hook.toString(), prefix: inside(plugin, hook, 23) ? hex(hook, 23) : null, rets: [hookRetA, hookRetB] },
      unhook: { address: unhook.toString(), prefix: inside(plugin, unhook, 23) ? hex(unhook, 23) : null, ret: unhookRet }
    });
    return;
  }

  // Observe the plugin detour, not d3d9!EndScene: the latter is already inline-
  // patched by the bridge's MinHook while this probe runs.
  const pluginEndScene = plugin.base.add(0x33ca0);
  listener = Interceptor.attach(pluginEndScene, {
    onEnter(args) {
      if (completed) return;
      completed = true;
      const device = args[0];
      const vtable = device.readPointer();
      const endCurrent = vtable.add(42 * Process.pointerSize).readPointer();
      const stretchCurrent = vtable.add(34 * Process.pointerSize).readPointer();
      const resetCurrent = vtable.add(16 * Process.pointerSize).readPointer();
      const endTargetOwner = owner(endTarget);
      const resetTargetOwner = owner(resetTarget);
      const supported = endTargetOwner !== null && endTargetOwner.startsWith(d3d9.name + '+') &&
        resetTargetOwner !== null && resetTargetOwner.startsWith(d3d9.name + '+');
      send({
        type: 'decal_reload_contract',
        supported,
        plugin: { size: plugin.size, path: plugin.path },
        pluginEndScene: pluginEndScene.toString(),
        hook: { address: hook.toString(), prefix: hex(hook, 23), rets: [hookRetA, hookRetB] },
        unhook: { address: unhook.toString(), prefix: hex(unhook, 23), ret: unhookRet },
        saved: {
          endAddress: savedEndAddress.toString(), endTarget: endTarget.toString(), endOwner: endTargetOwner,
          resetAddress: savedResetAddress.toString(), resetTarget: resetTarget.toString(), resetOwner: resetTargetOwner
        },
        device: {
          address: device.toString(), vtable: vtable.toString(),
          endCurrent: endCurrent.toString(), endOwner: owner(endCurrent),
          stretchCurrent: stretchCurrent.toString(), stretchOwner: owner(stretchCurrent),
          resetCurrent: resetCurrent.toString(), resetOwner: owner(resetCurrent)
        }
      });
    }
  });
}

function cleanup() {
  if (listener !== null) {
    listener.detach();
    listener = null;
  }
  return true;
}

try { main(); } catch (e) { send({ type: 'fatal', error: String(e) }); }
