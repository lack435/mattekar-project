// world_map_fellowship_disband_probe.js -- ADR 0026 P6 stale cleanup proof.
//
// Extends the bounded fellowship observer and disbands the controlled one-member
// fellowship through the client's own CM_Fellowship::Event_Quit action.
'use strict';

// #include world_map_fellowship_probe.js

const DISBAND_EVENT_RVA = 0x2a7140;
const fEventQuit = new NativeFunction(
  BASE.add(DISBAND_EVENT_RVA), 'int', ['uint32'], 'mscdecl');
let disbandStartMs = 0;
let disbandSent = false;

try {
  const disbandEndScene = fellowshipEndScene;
  if (disbandEndScene.isNull()) throw new Error('base EndScene is unavailable');
  Interceptor.attach(disbandEndScene, {
    onEnter() {
      const now = Date.now();
      if (disbandStartMs === 0) disbandStartMs = now;
      if (disbandSent || now - disbandStartMs < 1000) return;
      disbandSent = true;
      try {
        const result = fEventQuit(1) & 0xff;
        send({
          type: 'world_map_fellowship_disband_sent',
          elapsed_ms: now - disbandStartMs,
          result: result,
        });
      } catch (error) {
        send({
          type: 'world_map_fellowship_disband_error',
          error: String(error && error.stack ? error.stack : error),
        });
      }
    },
  });
  send({
    type: 'world_map_fellowship_disband_ready',
    event_quit: BASE.add(DISBAND_EVENT_RVA).toString(),
  });
} catch (error) {
  send({
    type: 'world_map_fellowship_disband_error',
    stage: 'pump',
    error: String(error && error.stack ? error.stack : error),
  });
}
