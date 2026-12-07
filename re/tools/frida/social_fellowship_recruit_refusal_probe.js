// social_fellowship_recruit_refusal_probe.js -- #2455 recruit-refusal proof (one client).
//
// ACE refuses a recruit whose target has "Ignore fellowship requests" on
// (Player.FellowshipRecruit) with a Fellowship-channel chat line and a
// GameEventWeenieError(FellowshipIgnoringRequests = 0x417). On one client the
// player can be both recruiter and target: ACE checks the target's option before
// anything else. This probe, with the player leading a fellowship:
//   1. turns the player's own IgnoreFellowshipRequests (PlayerOption 2) on;
//   2. recruits itself (CM_Fellowship::Event_Recruit) -> expect 0x417;
//   3. turns the option off again;
//   4. recruits itself again -> ACE's "already a member" chat line only (a silent
//      refusal: no WeenieError, so the bridge keeps its timeout for it).
// The bridge already MinHooks the two WeenieError handlers, so this listens on the
// function both forward to, ClientCommunicationSystem::HandleFailureEvent
// (0x172760), instead of on the handlers themselves.
// Run it through ac-bridge run_frida_probe (collect_seconds >= 12), in world, as
// the leader of a fellowship. PLAYER_IID is the test character's id.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const PLAYER_IID = 0x50000016;
const RVA = {
  playerSystem: 0x47119c,
  setOption: 0x1d4f20,
  getOption: 0x1d4af0,
  optionChangedEvent: 0x2a2330,
  eventRecruit: 0x2a7210,
  handleFailureEvent: 0x172760,
};
const PLAYER_MODULE_OFFSET = 0x34;
const OPTION_IGNORE_FELLOWSHIP_REQUESTS = 2;

const fSetOption = new NativeFunction(
  BASE.add(RVA.setOption), 'void', ['pointer', 'uint32', 'uint8'], 'thiscall');
const fGetOption = new NativeFunction(
  BASE.add(RVA.getOption), 'uint8', ['pointer', 'uint32'], 'thiscall');
const fOptionChanged = new NativeFunction(
  BASE.add(RVA.optionChangedEvent), 'uint8', ['uint32', 'int'], 'mscdecl');
const fRecruit = new NativeFunction(
  BASE.add(RVA.eventRecruit), 'uint8', ['uint32'], 'mscdecl');

function playerModule() {
  const system = BASE.add(RVA.playerSystem).readPointer();
  if (system.isNull()) throw new Error('player system is null');
  return system.add(PLAYER_MODULE_OFFSET);
}

function setIgnore(value) {
  const module = playerModule();
  fSetOption(module, OPTION_IGNORE_FELLOWSHIP_REQUESTS, value ? 1 : 0);
  const now = fGetOption(module, OPTION_IGNORE_FELLOWSHIP_REQUESTS);
  const sent = fOptionChanged(OPTION_IGNORE_FELLOWSHIP_REQUESTS, value ? 1 : 0);
  return { option: now, sent };
}

let startMs = 0;
const STEPS = [
  { at_ms: 0, name: 'ignore_on', run: () => setIgnore(true) },
  { at_ms: 2000, name: 'recruit_self_ignoring', run: () => fRecruit(PLAYER_IID) },
  { at_ms: 6000, name: 'ignore_off', run: () => setIgnore(false) },
  { at_ms: 8000, name: 'recruit_self_member', run: () => fRecruit(PLAYER_IID) },
];
let nextStep = 0;

try {
  Interceptor.attach(BASE.add(RVA.handleFailureEvent), {
    onEnter(args) {
      send({
        type: 'failure_event',
        elapsed_ms: startMs ? Date.now() - startMs : 0,
        ecx: this.context.ecx.toString(),
        arg0: '0x' + args[0].toUInt32().toString(16),
        arg1: '0x' + args[1].toUInt32().toString(16),
        thread: Process.getCurrentThreadId(),
      });
    },
  });
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      const now = Date.now();
      if (startMs === 0) startMs = now;
      const elapsed = now - startMs;
      if (nextStep < STEPS.length && elapsed >= STEPS[nextStep].at_ms) {
        const step = STEPS[nextStep++];
        try {
          send({ type: 'step', name: step.name, elapsed_ms: elapsed, result: step.run() });
        } catch (error) {
          send({ type: 'step_error', name: step.name, error: String(error) });
        }
      }
    },
  });
  send({ type: 'ready', end_scene: endScene.toString(),
    failure_event_bytes: Array.from(new Uint8Array(
      BASE.add(RVA.handleFailureEvent).readByteArray(8))).map((b) => b.toString(16)) });
} catch (error) {
  send({ type: 'error', error: String(error && error.stack ? error.stack : error) });
}
