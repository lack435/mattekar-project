// render_bypass_spike_uipass.js -- variant: skip StartFrame, SmartBox::Draw and EndFrame, but
// run the legacy UI pass (RenderUI::RenderObjects) from the EndFrame stub with no scene begun.
// Tests whether chat-command dispatch / teleport processing lives in the UI pass.
'use strict';
const UI_PASS_VARIANT = true;
// #include render_bypass_spike.js
