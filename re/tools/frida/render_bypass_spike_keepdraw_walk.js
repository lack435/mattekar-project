// render_bypass_spike_keepdraw_walk.js -- variant: skip only SceneTool::StartFrame and
// SceneTool::EndFrame, KEEP SmartBox::Draw (its draw calls fail fast with no scene begun),
// plus a 10 s self-driven walk. Isolates whether SmartBox::Draw carries simulation work.
'use strict';
const KEEP_DRAW_VARIANT = true;
const WALK_SECONDS = 10;
// #include render_bypass_spike.js
