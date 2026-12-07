// world_map_fellowship_create_probe.js -- controlled ADR 0026 P6 setup.
//
// Creates the single-member MapProbe fellowship through the client's own
// CM_Fellowship::Event_Create path. The server remains authoritative.
// Run through ac-bridge run_frida_probe on the disposable test character.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  pstringCtor: 0x08c3e0,
  pstringDtor: 0x0011b0,
  eventCreate: 0x2a7700,
};

const fPStringCtor = new NativeFunction(
  BASE.add(RVA.pstringCtor), 'pointer', ['pointer', 'pointer'], 'thiscall');
const fPStringDtor = new NativeFunction(
  BASE.add(RVA.pstringDtor), 'void', ['pointer'], 'thiscall');
const fEventCreate = new NativeFunction(
  BASE.add(RVA.eventCreate), 'int', ['pointer', 'uint32'], 'mscdecl');

let fired = false;

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (fired) return;
      fired = true;
      const value = Memory.alloc(Process.pointerSize);
      value.writePointer(NULL);
      const source = Memory.allocUtf8String('MapProbe');
      try {
        fPStringCtor(value, source);
        const inner = value.readPointer();
        send({
          type: 'world_map_fellowship_create_stage',
          stage: 'pstring_ready',
          object: value.toString(),
          pstring: inner.toString(),
        });
        const result = fEventCreate(value, 0) & 0xff;
        send({
          type: 'world_map_fellowship_create_sent',
          result: result,
          pstring: inner.toString(),
        });
      } catch (error) {
        send({
          type: 'world_map_fellowship_create_error',
          error: String(error && error.stack ? error.stack : error),
        });
      } finally {
        if (!value.readPointer().isNull()) fPStringDtor(value);
      }
    },
  });
  send({
    type: 'world_map_fellowship_create_ready',
    end_scene: endScene.toString(),
    event_create: BASE.add(RVA.eventCreate).toString(),
  });
} catch (error) {
  send({
    type: 'world_map_fellowship_create_error',
    stage: 'pump',
    error: String(error && error.stack ? error.stack : error),
  });
}
