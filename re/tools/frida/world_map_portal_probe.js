// world_map_portal_probe.js -- ADR 0026 P0 portal-space lifecycle proof.
//
// Samples the retail map owner at 50 ms cadence, sends one bounded surface
// teleport through the client's own chat-command path, and keeps sampling through
// portal space and acquisition. Run through ac-bridge run_frida_probe for 10 s.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  playerGlobal: 0x444d68,
  smartBoxGlobal: 0x43da58,
  getPlayerSystem: 0x15e1d0,
  mapPrimaryVtable: 0x3abfc0,
  mapSecondaryVtable: 0x3abd18,
  mapUpdate: 0x0a21e0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
  getCommunication: 0x16f230,
  onChatCommand: 0x1821a0,
  pstringCtorW: 0x2730,
  pstringDtorW: 0x11b0,
};

const COMMAND = '@tele 42.75n,33.95e';
const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const UI_REGION_FLAGS = 0xa4;
const PLAYER_CELL = 76;
const SMARTBOX_CREATURE_MODE = 0xbc;
const SMARTBOX_PLAYER = 0xf8;
const SAMPLE_INTERVAL_MS = 50;
const COMMAND_DELAY_MS = 1000;
const PROBE_MS = 9000;

const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const fGetCommunication = new NativeFunction(
  BASE.add(RVA.getCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(
  BASE.add(RVA.onChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(
  BASE.add(RVA.pstringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(
  BASE.add(RVA.pstringDtorW), 'void', ['pointer'], 'thiscall');
const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);

function readable(p, bytes) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(range.base.add(range.size)) < 0;
}

function player() {
  try {
    return BASE.add(RVA.playerGlobal).readPointer();
  } catch (e) {
    return ptr(0);
  }
}

function creatureMode(p) {
  try {
    const smartBox = BASE.add(RVA.smartBoxGlobal).readPointer();
    if (smartBox.isNull() || p.isNull()) return null;
    if (!smartBox.add(SMARTBOX_PLAYER).readPointer().equals(p)) return null;
    return smartBox.add(SMARTBOX_CREATURE_MODE).readS32();
  } catch (e) {
    return null;
  }
}

function validMapUi(p) {
  try {
    if (!readable(p, MAP_SIZE)) return false;
    if (!p.readPointer().equals(BASE.add(RVA.mapPrimaryVtable))) return false;
    if (!p.add(MAP_SECONDARY_VTABLE).readPointer().equals(
        BASE.add(RVA.mapSecondaryVtable))) return false;
    const x0 = p.add(MAP_MARKER_AREA).readS32();
    const y0 = p.add(MAP_MARKER_AREA + 4).readS32();
    const x1 = p.add(MAP_MARKER_AREA + 8).readS32();
    const y1 = p.add(MAP_MARKER_AREA + 12).readS32();
    return !p.add(MAP_PLAYER_ICON).readPointer().isNull() &&
      x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 &&
      x1 - x0 < 4096 && y1 - y0 < 4096;
  } catch (e) {
    return false;
  }
}

function findMapUi() {
  const matches = [];
  const vtable = BASE.add(RVA.mapPrimaryVtable);
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try {
      hits = Memory.scanSync(range.base, range.size, vtable.toMatchPattern());
    } catch (e) {
      continue;
    }
    for (const hit of hits) {
      if (validMapUi(hit.address)) matches.push(hit.address);
    }
  }
  return matches;
}

function sendCommand(text) {
  const communication = fGetCommunication();
  if (communication.isNull()) throw new Error('communication system is null');
  const wide = Memory.allocUtf16String(text);
  const pstring = Memory.alloc(Process.pointerSize);
  pstring.writePointer(NULL);
  fPStringCtorW(pstring, wide);
  try {
    return fOnChatCommand(communication, pstring, 0) | 0;
  } finally {
    fPStringDtorW(pstring);
  }
}

let mapUi = ptr(0);
let playerIcon = ptr(0);
let hook = null;
let startedMs = 0;
let lastSampleMs = 0;
let commandSent = false;
let sampleCount = 0;
let done = false;

function sample(now) {
  const p = player();
  const playerSystem = fGetPlayerSystem();
  const mapValid = validMapUi(mapUi);
  const record = {
    type: 'world_map_portal_sample',
    sample: ++sampleCount,
    elapsed_ms: now - startedMs,
    command_sent: commandSent,
    map_ui_valid: mapValid,
    player: p.toString(),
    player_system: playerSystem.toString(),
    creature_mode: creatureMode(p),
  };
  if (!p.isNull() && readable(p, PLAYER_CELL + 4)) {
    const cell = p.add(PLAYER_CELL).readU32();
    record.cell = '0x' + cell.toString(16).padStart(8, '0');
  }
  if (!playerSystem.isNull()) {
    eastWestOut.writeDouble(0);
    northSouthOut.writeDouble(0);
    record.outside = (fIsOutside(playerSystem) & 0xff) !== 0;
    record.coordinates_valid =
      (fInqPlayerCoords(playerSystem, eastWestOut, northSouthOut) & 0xff) !== 0;
    record.east_west = eastWestOut.readDouble();
    record.north_south = northSouthOut.readDouble();
  }
  if (mapValid && readable(playerIcon, UI_REGION_FLAGS + 4)) {
    record.player_icon_flags_before = playerIcon.add(UI_REGION_FLAGS).readU32();
    record.update_return = (fMapUpdate(mapUi) & 0xff) !== 0;
    record.player_icon_flags_after = playerIcon.add(UI_REGION_FLAGS).readU32();
  }
  send(record);
}

function finish(reason) {
  if (done) return;
  done = true;
  send({
    type: 'world_map_portal_complete',
    reason: reason,
    samples: sampleCount,
    command_sent: commandSent,
  });
  if (hook !== null) {
    hook.detach();
    hook = null;
  }
}

try {
  const matches = findMapUi();
  if (matches.length !== 1) throw new Error('expected one gmMapUI, found ' + matches.length);
  mapUi = matches[0];
  playerIcon = mapUi.add(MAP_PLAYER_ICON).readPointer();
  const endScene = resolveEndScene();
  hook = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      const now = Date.now();
      if (startedMs === 0) {
        startedMs = now;
        send({
          type: 'world_map_portal_started',
          map_ui: mapUi.toString(),
          command: COMMAND,
          end_scene: endScene.toString(),
          end_scene_rva: endSceneRva(endScene),
        });
      }
      if (!commandSent && now - startedMs >= COMMAND_DELAY_MS) {
        const result = sendCommand(COMMAND);
        commandSent = true;
        send({ type: 'world_map_portal_command', command: COMMAND, result: result });
      }
      if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
        lastSampleMs = now;
        sample(now);
      }
      if (now - startedMs >= PROBE_MS) finish('bounded_probe_complete');
    },
  });
} catch (e) {
  send({
    type: 'world_map_portal_error',
    error: String(e && e.stack ? e.stack : e),
  });
  finish('setup_error');
}
