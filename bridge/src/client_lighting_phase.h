// client_lighting_phase.h -- apply/restore one AC-authored outdoor lighting phase.
//
// Bridge-native replacement for the Frida client_lighting_phase.js probe (ADR
// 0043). Drives the client's own GameTime clock + CRegionDesc::GetLighting +
// LScape::SetDayLight so it never invents sun/ambient values -- it asks the
// client for the lighting at a given time-of-day fraction and applies it in
// immediate mode. Render-thread only (call from the EndScene action-mailbox
// consumer); guarded so a bad call cannot crash the client.
#pragma once
#include <stdint.h>

// Apply the AC-authored lighting for time-of-day fraction `phase` in [0,1).
// Returns false if `phase` is out of range or the client world is not yet
// initialized (no GameTime/region/LScape).
bool AcBridge_ApplyClientLightingPhase(uintptr_t base, float phase);

// Invalidate the temporary day origin and return the client to its normal
// GameTime/LScape day/night path. Returns false if the world is not initialized.
bool AcBridge_RestoreClientLightingPhase(uintptr_t base);
