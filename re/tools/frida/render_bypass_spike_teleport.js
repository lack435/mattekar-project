// render_bypass_spike_teleport.js -- all three functions skipped (bridge shim in the EndFrame
// stub) and a @telepoi dispatched FROM INSIDE the probe 3 s after arming, so the teleport
// really happens while the span is skipped. Watch creature_mode, the player cell and position.
'use strict';
const CHAT_AT_SECONDS = 3;
// #include render_bypass_spike.js
