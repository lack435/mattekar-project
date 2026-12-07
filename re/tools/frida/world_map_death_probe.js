// world_map_death_probe.js -- ADR 0026 P0 death/resurrection lifecycle proof.
//
// Sends one explicitly approved client-native suicide event and samples the
// retail map through the automatic lifestone transition. Run through ac-bridge
// run_frida_probe for 60 s only in the disposable test environment.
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
  suicide: 0x2a2920,
};

const ACTION = 'CM_Character_Event_Suicide';
const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const UI_REGION_FLAGS = 0xa4;
const PLAYER_CELL = 76;
const SMARTBOX_CREATURE_MODE = 0xbc;
const SMARTBOX_PLAYER = 0xf8;
const SAMPLE_INTERVAL_MS = 100;
const HEARTBEAT_MS = 5000;
const COMMAND_DELAY_MS = 1000;
const STABLE_REACQUIRE_MS = 2000;
const PROBE_MS = 55000;

const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const fSuicide = new NativeFunction(
  BASE.add(RVA.suicide), 'int', [], 'mscdecl');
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

let mapUi = ptr(0);
let playerIcon = ptr(0);
let endSceneHook = null;
let startedMs = 0;
let lastSampleMs = 0;
let lastEmitMs = 0;
let actionSent = false;
let sawUnavailable = false;
let sawPortalMode = false;
let sawReacquired = false;
let cellChanged = false;
let reacquiredMs = null;
let initialPlayer = ptr(0);
let initialCell = null;
let lastSignature = '';
let sampleCount = 0;
let done = false;

function sample(now) {
  const p = player();
  const playerSystem = fGetPlayerSystem();
  const mapValid = validMapUi(mapUi);
  const record = {
    type: 'world_map_death_sample',
    sample: ++sampleCount,
    elapsed_ms: now - startedMs,
    action_sent: actionSent,
    map_ui_valid: mapValid,
    player: p.toString(),
    creature_mode: creatureMode(p),
  };
  if (!p.isNull() && readable(p, PLAYER_CELL + 4)) {
    const cell = p.add(PLAYER_CELL).readU32();
    record.cell = '0x' + cell.toString(16).padStart(8, '0');
    if (actionSent && initialCell !== null && record.cell !== initialCell) {
      cellChanged = true;
    }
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
    record.icon_visible = (record.player_icon_flags_after & 0x2) !== 0;
  }

  const unavailable = p.isNull() || record.coordinates_valid !== true;
  if (actionSent && unavailable) sawUnavailable = true;
  if (actionSent && record.creature_mode === 1) sawPortalMode = true;
  const reacquired = sawPortalMode && !p.isNull() && record.creature_mode === 0 &&
    record.outside === true && record.coordinates_valid === true &&
    record.icon_visible === true;
  if (reacquired && !sawReacquired) {
    sawReacquired = true;
    reacquiredMs = now;
  }

  const signature = [record.player, record.cell, record.creature_mode,
    record.outside, record.coordinates_valid, record.icon_visible].join('|');
  if (signature !== lastSignature || now - lastEmitMs >= HEARTBEAT_MS) {
    lastSignature = signature;
    lastEmitMs = now;
    send(record);
  }
}

function finish(reason) {
  if (done) return;
  done = true;
  send({
    type: 'world_map_death_complete',
    reason: reason,
    samples: sampleCount,
    action_sent: actionSent,
    saw_unavailable: sawUnavailable,
    saw_portal_mode: sawPortalMode,
    saw_reacquired: sawReacquired,
    cell_changed: cellChanged,
    death_lifecycle_complete:
      actionSent && sawPortalMode && sawReacquired,
    initial_player: initialPlayer.toString(),
    initial_cell: initialCell,
    map_ui_valid: validMapUi(mapUi),
  });
  if (endSceneHook !== null) endSceneHook.detach();
  endSceneHook = null;
}

try {
  const matches = findMapUi();
  if (matches.length !== 1) throw new Error('expected one gmMapUI, found ' + matches.length);
  mapUi = matches[0];
  playerIcon = mapUi.add(MAP_PLAYER_ICON).readPointer();
  initialPlayer = player();
  if (!initialPlayer.isNull() && readable(initialPlayer, PLAYER_CELL + 4)) {
    initialCell = '0x' + initialPlayer.add(PLAYER_CELL).readU32().toString(16).padStart(8, '0');
  }
  const endScene = resolveEndScene();
  endSceneHook = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      const now = Date.now();
      if (startedMs === 0) {
        startedMs = now;
        send({
          type: 'world_map_death_started',
          map_ui: mapUi.toString(),
          player: initialPlayer.toString(),
          cell: initialCell,
          action: ACTION,
          end_scene: endScene.toString(),
          end_scene_rva: endSceneRva(endScene),
        });
      }
      if (!actionSent && now - startedMs >= COMMAND_DELAY_MS) {
        const result = fSuicide() | 0;
        actionSent = true;
        send({ type: 'world_map_death_action', action: ACTION, result: result });
      }
      if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
        lastSampleMs = now;
        sample(now);
      }
      if (sawReacquired && now - reacquiredMs >= STABLE_REACQUIRE_MS) {
        finish('stable_reacquisition');
      } else if (now - startedMs >= PROBE_MS) {
        finish('bounded_probe_complete');
      }
    },
  });
} catch (e) {
  send({
    type: 'world_map_death_error',
    error: String(e && e.stack ? e.stack : e),
  });
  finish('setup_error');
}
