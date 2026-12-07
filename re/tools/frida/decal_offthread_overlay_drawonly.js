// decal_offthread_overlay_drawonly.js -- the #1438 FALLBACK design measured: skip only
// SmartBox::Draw (the client's world) on the sim thread, keep StartFrame/EndFrame so Decal
// draws and the bridge captures in the client's own EndScene. Same 25 s turn as the baseline.
'use strict';
const DRAW_ONLY_VARIANT = true;
const NO_PASS = true;
const TURN_SECONDS = 25;
// #include decal_offthread_overlay_spike.js
