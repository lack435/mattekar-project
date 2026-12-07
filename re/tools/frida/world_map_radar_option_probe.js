// world_map_radar_option_probe.js -- ADR 0026 P0 radar-independence proof.
//
// On one client render frame, toggle CoordinatesOnRadar through the client-owned
// local setter and server event, sample the retail world-map decision and marker,
// then restore the original value through the same path. Run only on a disposable
// test character and verify the terminal `world_map_radar_option_restored` event.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  playerSystemGlobal: 0x47119c,
  getOption: 0x1d4af0,
  setOption: 0x1d4f20,
  playerOptionChangedEvent: 0x2a2330,
  mapPrimaryVtable: 0x3abfc0,
  mapSecondaryVtable: 0x3abd18,
  mapUpdate: 0x0a21e0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
};
const PLAYER_MODULE = 0x34;
const COORDINATES_ON_RADAR = 20;
const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const UI_REGION_FLAGS = 0xa4;

const fGetOption = new NativeFunction(
  BASE.add(RVA.getOption), 'int', ['pointer', 'uint32'], 'thiscall');
const fSetOption = new NativeFunction(
  BASE.add(RVA.setOption), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
const fSendOptionChanged = new NativeFunction(
  BASE.add(RVA.playerOptionChangedEvent), 'int', ['uint32', 'int'], 'mscdecl');
const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);

function readable(p, bytes) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(range.base.add(range.size)) < 0;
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
  const primary = BASE.add(RVA.mapPrimaryVtable);
  const matches = [];
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try {
      hits = Memory.scanSync(range.base, range.size, primary.toMatchPattern());
    } catch (e) {
      continue;
    }
    for (const hit of hits) {
      if (validMapUi(hit.address)) matches.push(hit.address);
    }
  }
  if (matches.length !== 1) {
    throw new Error('expected one live gmMapUI, found ' + matches.length);
  }
  return matches[0];
}

function writeAuthoritative(playerModule, value) {
  fSetOption(playerModule, COORDINATES_ON_RADAR, value);
  const local = fGetOption(playerModule, COORDINATES_ON_RADAR) ? 1 : 0;
  const sent = local === value ? fSendOptionChanged(COORDINATES_ON_RADAR, value) & 0xff : 0;
  return { requested: value, local_after: local, matched: local === value, event_sent: sent };
}

function snapshot(mapUi, playerSystem, playerModule, label) {
  eastWestOut.writeDouble(0);
  northSouthOut.writeDouble(0);
  const coordinatesValid =
    (fInqPlayerCoords(playerSystem, eastWestOut, northSouthOut) & 0xff) !== 0;
  const playerIcon = mapUi.add(MAP_PLAYER_ICON).readPointer();
  const flagsBefore = playerIcon.add(UI_REGION_FLAGS).readU32();
  const updateResult = (fMapUpdate(mapUi) & 0xff) !== 0;
  return {
    label: label,
    option: fGetOption(playerModule, COORDINATES_ON_RADAR) ? 1 : 0,
    outside: (fIsOutside(playerSystem) & 0xff) !== 0,
    coordinates_valid: coordinatesValid,
    east_west: eastWestOut.readDouble(),
    north_south: northSouthOut.readDouble(),
    update_return: updateResult,
    player_icon_flags_before: flagsBefore,
    player_icon_flags_after: playerIcon.add(UI_REGION_FLAGS).readU32(),
  };
}

let hook = null;
let completed = false;
let dispatching = false;

function detach() {
  completed = true;
  if (hook !== null) {
    hook.detach();
    hook = null;
  }
}

try {
  const mapUi = findMapUi();
  const endScene = resolveEndScene();
  hook = Interceptor.attach(endScene, {
    onEnter() {
      if (completed || dispatching) return;
      dispatching = true;
      let playerModule = ptr(0);
      let original = 0;
      let restoreRequired = false;
      try {
        const playerSystem = BASE.add(RVA.playerSystemGlobal).readPointer();
        if (playerSystem.isNull()) throw new Error('player system is null');
        playerModule = playerSystem.add(PLAYER_MODULE);
        original = fGetOption(playerModule, COORDINATES_ON_RADAR) ? 1 : 0;
        const changed = original ? 0 : 1;
        const before = snapshot(mapUi, playerSystem, playerModule, 'before');
        restoreRequired = true;
        const change = writeAuthoritative(playerModule, changed);
        if (!change.matched || change.event_sent === 0) {
          throw new Error('client rejected CoordinatesOnRadar change');
        }
        const during = snapshot(mapUi, playerSystem, playerModule, 'during');
        const restore = writeAuthoritative(playerModule, original);
        restoreRequired = false;
        const after = snapshot(mapUi, playerSystem, playerModule, 'after');
        send({
          type: 'world_map_radar_option_restored',
          map_ui: mapUi.toString(),
          player_system: playerSystem.toString(),
          original: original,
          changed: changed,
          before: before,
          change: change,
          during: during,
          restore: restore,
          after: after,
          restored: restore.matched && restore.event_sent !== 0 && after.option === original,
        });
      } catch (e) {
        let fallback = null;
        if (restoreRequired && !playerModule.isNull()) {
          try {
            fallback = writeAuthoritative(playerModule, original);
          } catch (restoreError) {
            fallback = { error: String(restoreError) };
          }
        }
        send({
          type: 'world_map_radar_option_error',
          error: String(e && e.stack ? e.stack : e),
          fallback: fallback,
        });
      } finally {
        dispatching = false;
        detach();
      }
    },
  });
  send({
    type: 'world_map_radar_option_ready',
    map_ui: mapUi.toString(),
    end_scene: endScene.toString(),
    end_scene_rva: endSceneRva(endScene),
  });
} catch (e) {
  send({
    type: 'world_map_radar_option_error',
    error: String(e && e.stack ? e.stack : e),
  });
  detach();
}
