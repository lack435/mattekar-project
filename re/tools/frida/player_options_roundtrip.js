// player_options_roundtrip.js -- ADR 0021 P0 destructive live option proof.
//
// The probe snapshots all 52 PlayerOption values/defaults, toggles the low-risk
// CoordinatesOnRadar option through the client-owned local setter plus the client-owned
// server event, lets the client finish that EndScene, and restores the original value
// from the same render-thread hook. A separate clean relog is still required to prove
// server persistence across a player identity boundary; see re/offsets/player-options.md.
//
// Run only against a disposable test character:
//   ac-bridge run_frida_probe(script_name="player_options_roundtrip.js")
'use strict';

// Resolve the per-frame client render-thread pump at run time. Never hardcode a system
// d3d9.dll address or call the client option functions from Frida's worker thread.
// #include _endscene.js

const module = Process.getModuleByName('acclient.exe');
const RVA = {
  playerSystem: 0x47119c,
  getOption: 0x1d4af0,
  setOption: 0x1d4f20,
  getDefaultOptionValue: 0x1d3a30,
  playerOptionChangedEvent: 0x2a2330,
};
const OPTION_COUNT = 52;
const COORDINATES_ON_RADAR = 20;
const PLAYER_MODULE_OFFSET = 0x34;

const getOption = new NativeFunction(
  module.base.add(RVA.getOption), 'int', ['pointer', 'uint32'], 'thiscall');
const setOption = new NativeFunction(
  module.base.add(RVA.setOption), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
const getDefaultOptionValue = new NativeFunction(
  module.base.add(RVA.getDefaultOptionValue), 'int', ['uint32'], 'stdcall');
const sendPlayerOptionChanged = new NativeFunction(
  module.base.add(RVA.playerOptionChangedEvent), 'int', ['uint32', 'int'], 'mscdecl');

let hook = null;
let dispatching = false;
let completed = false;

function currentPlayerModule() {
  const playerSystem = module.base.add(RVA.playerSystem).readPointer();
  if (playerSystem.isNull()) return null;
  return playerSystem.add(PLAYER_MODULE_OFFSET);
}

function readOption(playerModule, option) {
  return getOption(playerModule, option) ? 1 : 0;
}

function writeAuthoritative(playerModule, option, value) {
  setOption(playerModule, option, value);
  const local = readOption(playerModule, option);
  if (local !== value) {
    return { local, matched: false, sent: 0 };
  }
  const sent = sendPlayerOptionChanged(option, value) & 0xff;
  return { local, matched: true, sent };
}

function detach() {
  completed = true;
  if (hook !== null) {
    hook.detach();
    hook = null;
  }
}

try {
  const endScene = resolveEndScene();
  hook = Interceptor.attach(endScene, {
    onEnter() {
      this.changed = false;
      if (completed || dispatching) return;
      dispatching = true;
      try {
        const playerModule = currentPlayerModule();
        if (playerModule === null) return;

        const values = [];
        const defaults = [];
        for (let option = 0; option < OPTION_COUNT; ++option) {
          values.push(readOption(playerModule, option));
          defaults.push(getDefaultOptionValue(option) ? 1 : 0);
        }
        const original = values[COORDINATES_ON_RADAR];
        const changed = original ? 0 : 1;
        this.playerModule = playerModule;
        this.original = original;
        this.restoreRequired = true;
        const result = writeAuthoritative(
          playerModule, COORDINATES_ON_RADAR, changed);
        if (!result.matched || result.sent === 0) {
          let fallback = null;
          try {
            fallback = writeAuthoritative(
              playerModule, COORDINATES_ON_RADAR, original);
          } catch (restoreError) {
            fallback = { error: String(restoreError) };
          }
          send({
            type: 'player_options_write_rejected',
            player_module: playerModule.toString(),
            option: COORDINATES_ON_RADAR,
            requested: changed,
            local_after: result.local,
            event_sent: result.sent,
            fallback,
          });
          detach();
          return;
        }

        this.changed = true;
        this.changedValue = changed;
        send({
          type: 'player_options_changed',
          player_module: playerModule.toString(),
          option_count: OPTION_COUNT,
          option: COORDINATES_ON_RADAR,
          original,
          requested: changed,
          local_after: result.local,
          event_sent: result.sent,
          values,
          defaults,
        });
      } catch (error) {
        let fallback = null;
        if (this.restoreRequired) {
          try {
            fallback = writeAuthoritative(
              this.playerModule, COORDINATES_ON_RADAR, this.original);
          } catch (restoreError) {
            fallback = { error: String(restoreError) };
          }
        }
        send({
          type: 'player_options_error',
          stage: 'change',
          message: String(error),
          fallback,
        });
        detach();
      } finally {
        dispatching = false;
      }
    },

    onLeave() {
      if (!this.changed || completed || dispatching) return;
      dispatching = true;
      try {
        const observed = readOption(this.playerModule, COORDINATES_ON_RADAR);
        const result = writeAuthoritative(
          this.playerModule, COORDINATES_ON_RADAR, this.original);
        send({
          type: 'player_options_restored',
          player_module: this.playerModule.toString(),
          option: COORDINATES_ON_RADAR,
          observed_during_frame: observed,
          expected_changed: this.changedValue,
          requested: this.original,
          local_after: result.local,
          local_matched: result.matched,
          event_sent: result.sent,
        });
      } catch (error) {
        // We are still on the client render thread. Make one bounded best-effort restore
        // before detaching, then report both outcomes for manual recovery if needed.
        let fallback = null;
        try {
          fallback = writeAuthoritative(
            this.playerModule, COORDINATES_ON_RADAR, this.original);
        } catch (restoreError) {
          fallback = { error: String(restoreError) };
        }
        send({
          type: 'player_options_error',
          stage: 'restore',
          message: String(error),
          fallback,
        });
      } finally {
        dispatching = false;
        detach();
      }
    },
  });
} catch (error) {
  send({ type: 'player_options_error', stage: 'pump', message: String(error) });
  detach();
}
