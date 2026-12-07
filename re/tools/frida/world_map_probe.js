// world_map_probe.js -- ADR 0026 P0 retail world-map player-marker probe.
//
// Samples the client-owned gmMapUI::Update path on the render thread even when
// achost keeps the retail UI hidden. The sample records the retail IsOutside
// decision, the independent coordinate query, the CoordinatesOnRadar option,
// and the player marker's visible bit. It changes no gameplay or server state;
// calling gmMapUI::Update refreshes only the dormant retail map controls.
//
// Run through the ac-bridge run_frida_probe MCP tool.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;

const RVA = {
  mapPrimaryVtable: 0x3abfc0,
  mapSecondaryVtable: 0x3abd18,
  mapUpdate: 0x0a21e0,
  placeMarker: 0x0a1be0,
  getPlayerSystem: 0x15e1d0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
  coordinatesOnRadar: 0x1d40c0,
};

const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_COORDINATE_TEXT = 0x600;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const PLAYER_MODULE = 0x34;
const UI_REGION_FLAGS = 0xa4;
const SAMPLE_INTERVAL_MS = 500;
const MAX_SAMPLES = 100;

const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const fCoordinatesOnRadar = new NativeFunction(
  BASE.add(RVA.coordinatesOnRadar), 'int', ['pointer'], 'thiscall');

const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);
let mapUi = ptr(0);
let playerIcon = ptr(0);
let sampleCount = 0;
let lastSampleMs = 0;

function readable(p, bytes) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(range.base.add(range.size)) < 0;
}

function validateMapUi(p) {
  try {
    if (!readable(p, MAP_SIZE)) return false;
    if (!p.readPointer().equals(BASE.add(RVA.mapPrimaryVtable))) return false;
    if (!p.add(MAP_SECONDARY_VTABLE).readPointer().equals(
        BASE.add(RVA.mapSecondaryVtable))) return false;
    if (p.add(MAP_COORDINATE_TEXT).readPointer().isNull()) return false;
    if (p.add(MAP_PLAYER_ICON).readPointer().isNull()) return false;
    const x0 = p.add(MAP_MARKER_AREA).readS32();
    const y0 = p.add(MAP_MARKER_AREA + 4).readS32();
    const x1 = p.add(MAP_MARKER_AREA + 8).readS32();
    const y1 = p.add(MAP_MARKER_AREA + 12).readS32();
    return x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 &&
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
      if (validateMapUi(hit.address)) matches.push(hit.address);
    }
  }
  send({
    type: 'world_map_scan',
    matches: matches.map(p => p.toString()),
  });
  mapUi = matches.length === 1 ? matches[0] : ptr(0);
  return matches.length;
}

function sample() {
  if (!validateMapUi(mapUi)) {
    mapUi = ptr(0);
    playerIcon = ptr(0);
    if (findMapUi() !== 1) return;
  }
  playerIcon = mapUi.add(MAP_PLAYER_ICON).readPointer();
  if (!readable(playerIcon, UI_REGION_FLAGS + 4)) return;

  const playerSystem = fGetPlayerSystem();
  if (playerSystem.isNull() || !readable(playerSystem.add(PLAYER_MODULE), 1)) {
    send({ type: 'world_map_sample', sample: ++sampleCount, in_world: false });
    return;
  }

  eastWestOut.writeDouble(0);
  northSouthOut.writeDouble(0);
  const outside = (fIsOutside(playerSystem) & 0xff) !== 0;
  const coordinatesValid =
    (fInqPlayerCoords(playerSystem, eastWestOut, northSouthOut) & 0xff) !== 0;
  const coordinatesEnabled =
    (fCoordinatesOnRadar(playerSystem.add(PLAYER_MODULE)) & 0xff) !== 0;
  const record = {
    type: 'world_map_sample',
    sample: ++sampleCount,
    in_world: true,
    map_ui: mapUi.toString(),
    player_system: playerSystem.toString(),
    player_icon: playerIcon.toString(),
    outside: outside,
    coordinates_valid: coordinatesValid,
    coordinates_enabled_on_radar: coordinatesEnabled,
    east_west: eastWestOut.readDouble(),
    north_south: northSouthOut.readDouble(),
      next_update_before: mapUi.add(0x620).readDouble(),
      player_icon_flags_before: playerIcon.add(UI_REGION_FLAGS).readU32(),
    };

  try {
    record.update_return = (fMapUpdate(mapUi) & 0xff) !== 0;
  } catch (e) {
    record.update_error = String(e && e.stack ? e.stack : e);
  }
  record.next_update_after = mapUi.add(0x620).readDouble();
  record.player_icon_flags_after = playerIcon.add(UI_REGION_FLAGS).readU32();
  send(record);
}

findMapUi();

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      const now = Date.now();
      if (sampleCount >= MAX_SAMPLES || now - lastSampleMs < SAMPLE_INTERVAL_MS) return;
      lastSampleMs = now;
      sample();
    },
  });
  send({
    type: 'world_map_probe_ready',
    map_update: BASE.add(RVA.mapUpdate).toString(),
    map_update_rva: '0x' + RVA.mapUpdate.toString(16),
    place_marker: BASE.add(RVA.placeMarker).toString(),
    end_scene: endScene.toString(),
    end_scene_rva: endSceneRva(endScene),
  });
} catch (e) {
  send({
    type: 'world_map_probe_error',
    stage: 'pump',
    error: String(e && e.stack ? e.stack : e),
  });
}
