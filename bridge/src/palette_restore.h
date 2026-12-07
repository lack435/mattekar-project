// palette_restore.h -- give palette-swapped parts their palette back after a graphics reset
// (issue #3763; re/offsets/display-reset.md "Palette-swapped textures after a reset").
//
// Every device reset releases each palette-swapped texture, and CSurface::RestorePalShiftSurface
// rebuilds it on its next draw from the surface's stored palette (CSurface+0x70), else the base
// image's own. A character's ObjDesc palette lives on the part (CPhysicsPart+0xD8 shiftPal); by
// the time of a reset its surfaces no longer hold it, so retail rebuilds every recolored body
// part, robe and hair with the default palette until the object is created again.
//
// Each reset ends in GraphicsResource::RestoreLostResources (the lost-device restart, the
// display-change restart and the bridge's own device rebuild all reach it). The bridge hooks it
// and, after retail returns and before anything draws, re-applies every palette-swapped part's
// palette with retail's own CPhysicsPart::UsePalette, so the lazy rebuild finds the right one.
#pragma once

#include <windows.h>

// Install the hook at attach. False (prologue drift, MinHook refusal) leaves the reset path as
// retail has it: recolored parts come back with their default palette after a reset.
bool AcBridge_InstallPaletteRestore();
// Remove it under the eject park. Refuses (false) while a call is in flight or when a thread
// other than the render thread was ever seen in one.
bool AcBridge_RemovePaletteRestore(DWORD renderThreadId);
