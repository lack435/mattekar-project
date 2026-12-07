// frame_cadence_walk.js -- frame_cadence_probe.js with the character WALKING for the first
// WALK_SECONDS of the collection window (#1413: the mirror lag "worsens with movement").
// Run with collect_seconds a few seconds LONGER than WALK_SECONDS so the stop is observed
// before the collector unloads the script; a leftover motion would keep the character
// walking with no one to stop it.
'use strict';
const WALK_SECONDS = 10;
// #include frame_cadence_probe.js
