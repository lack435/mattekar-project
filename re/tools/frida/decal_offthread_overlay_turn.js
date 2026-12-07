// decal_offthread_overlay_turn.js -- decal_offthread_overlay_spike.js with a 25 s self-driven
// left turn after arming (the #1413 repro: the mirror camera moves, the editor renders hard)
// and the off-thread overlay pass at 10 Hz.
'use strict';
const TURN_SECONDS = 25;
const OVERLAY_HZ = 10;
// #include decal_offthread_overlay_spike.js
