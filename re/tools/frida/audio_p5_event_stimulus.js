// audio_p5_event_stimulus.js -- deterministic live client audio traffic for P5F cycles.
'use strict';

const IMAGE = Process.getModuleByName('acclient.exe');
const BASE = IMAGE.base;
const PLAY_WORLD_EXPLICIT_RVA = 0x1513b0;
const PLAY_AMBIENT_CENTER_RVA = 0x1514c0;
const PLAY_INTERFACE_DID_RVA = 0x1515f0;
const CREATE_SOUND_RVA = 0x151800;
const DESTROY_SOUND_RVA = 0x151870;
const PLAYER_OBJECT_RVA = 0x444d68;
const CLIENT_UI_SYSTEM_RVA = 0x471354;
const GET_UI_SOUND_TABLE_RVA = 0x164d50;
const WORLD_SOUND_DID = 0x0a000002;
const INTERFACE_SOUND_DID = 0x0a0003b3;
const INTERFACE_SOUND_TYPE = 0x72;

const playWorldExplicit = new NativeFunction(
  BASE.add(PLAY_WORLD_EXPLICIT_RVA), 'void',
  ['uint', 'pointer', 'float', 'float', 'float'], 'mscdecl');
const playAmbientCenter = new NativeFunction(
  BASE.add(PLAY_AMBIENT_CENTER_RVA), 'void',
  ['uint', 'pointer', 'float'], 'mscdecl');
const playInterfaceDid = new NativeFunction(
  BASE.add(PLAY_INTERFACE_DID_RVA), 'void', ['uint', 'float'], 'mscdecl');
const createSound = new NativeFunction(
  BASE.add(CREATE_SOUND_RVA), 'void', ['uint'], 'mscdecl');
const destroySound = new NativeFunction(
  BASE.add(DESTROY_SOUND_RVA), 'void', ['uint'], 'mscdecl');
const getUiSoundTable = new NativeFunction(
  BASE.add(GET_UI_SOUND_TABLE_RVA), 'pointer', ['pointer'], 'thiscall');

// #include _endscene.js

let completed = false;
Interceptor.attach(resolveEndScene(), {
  onEnter() {
    if (completed) return;
    completed = true;
    try {
      const player = BASE.add(PLAYER_OBJECT_RVA).readPointer();
      if (player.isNull()) throw new Error('live player pointer is null');
      const clientUi = BASE.add(CLIENT_UI_SYSTEM_RVA).readPointer();
      if (clientUi.isNull()) throw new Error('client UI system pointer is null');
      const soundTable = getUiSoundTable(clientUi);
      if (soundTable.isNull()) throw new Error('UI sound table is null');

      createSound(WORLD_SOUND_DID);
      try {
        playWorldExplicit(WORLD_SOUND_DID, player, 1.0, 1.0, 1.0);
      } finally {
        destroySound(WORLD_SOUND_DID);
      }

      createSound(INTERFACE_SOUND_DID);
      try {
        for (let index = 0; index < 4; index++) {
          playAmbientCenter(INTERFACE_SOUND_TYPE, soundTable, 1.0);
        }
        playInterfaceDid(INTERFACE_SOUND_DID, 1.0);
      } finally {
        destroySound(INTERFACE_SOUND_DID);
      }

      send({
        type: 'audio_p5_event_stimulus_result', ok: true,
        player: player.toString(), uiSoundTable: soundTable.toString(),
        worldDid: WORLD_SOUND_DID, ambientAttempts: 4,
        interfaceDid: INTERFACE_SOUND_DID, attemptedEvents: 6
      });
    } catch (e) {
      send({type: 'audio_p5_event_stimulus_error', error: String(e)});
    }
  }
});

send({type: 'audio_p5_event_stimulus_ready'});

rpc.exports = {
  cleanup() {
    completed = true;
    return true;
  }
};
