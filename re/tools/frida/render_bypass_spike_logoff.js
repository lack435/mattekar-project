// render_bypass_spike_logoff.js -- all three functions skipped (bridge shim in the EndFrame stub)
// and a client-native LogOffCharacter requested FROM INSIDE the probe 3 s after arming: does the
// character return to the list with the span skipped? Watch the player pointer go null.
'use strict';
const LOGOFF_AT_SECONDS = 3;
// #include render_bypass_spike.js
