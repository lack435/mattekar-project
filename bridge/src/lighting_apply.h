// lighting_apply.h -- apply UE debug-menu lighting overrides (AcDebugControl) to the
// client's inline LightParms global. Render-thread only (called from the EndScene hook).
#pragma once
#include "ac_bridge_protocol.h"

// Apply (or revert) the lighting override each publish tick. Call BEFORE
// AcBridge_PublishFrame so the same frame's mirror already reflects the override.
void AcBridge_ApplyLighting(AcBridgeShared* shared);

// Teardown: restore the client's original LightParms if an override is active.
// Must run on the render thread (same as AcBridge_ReleaseAllInput).
void AcBridge_RestoreLighting();
